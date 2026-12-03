import Foundation
import Metal
import MetalPerformanceShaders
import MetalPerformanceShadersGraph

enum ProbeError: Error {
    case failed(String)
}

func require(_ condition: Bool, _ message: String) throws {
    if !condition { throw ProbeError.failed(message) }
}

func makeBuffer(_ values: [Float], on device: MTLDevice) throws -> MTLBuffer {
    guard let buffer = values.withUnsafeBytes({ bytes in
        device.makeBuffer(bytes: bytes.baseAddress!, length: bytes.count, options: .storageModeShared)
    }) else { throw ProbeError.failed("Metal buffer allocation failed") }
    return buffer
}

func read(_ tensor: MPSGraphTensorData, count: Int) -> [Float] {
    var values = [Float](repeating: 0, count: count)
    values.withUnsafeMutableBytes { bytes in
        tensor.mpsndarray().readBytes(bytes.baseAddress!, strideBytes: nil)
    }
    return values
}

func verifyMetal(on device: MTLDevice, queue: MTLCommandQueue) throws -> [String: Any] {
    let source = """
    #include <metal_stdlib>
    using namespace metal;
    kernel void affine(device const float *x [[buffer(0)]],
                       device float *y [[buffer(1)]],
                       uint i [[thread_position_in_grid]]) {
        y[i] = 2.0f * x[i] + 3.0f;
    }
    """
    let library = try device.makeLibrary(source: source, options: nil)
    guard let function = library.makeFunction(name: "affine") else {
        throw ProbeError.failed("Metal function missing")
    }
    let pipeline = try device.makeComputePipelineState(function: function)
    let input = (0..<4096).map { Float($0) * 0.125 }
    let x = try makeBuffer(input, on: device)
    let y = try makeBuffer([Float](repeating: .nan, count: input.count), on: device)
    guard let command = queue.makeCommandBuffer(), let encoder = command.makeComputeCommandEncoder() else {
        throw ProbeError.failed("Metal command allocation failed")
    }
    encoder.setComputePipelineState(pipeline)
    encoder.setBuffer(x, offset: 0, index: 0)
    encoder.setBuffer(y, offset: 0, index: 1)
    encoder.dispatchThreads(MTLSize(width: input.count, height: 1, depth: 1),
                            threadsPerThreadgroup: MTLSize(width: min(256, pipeline.maxTotalThreadsPerThreadgroup), height: 1, depth: 1))
    encoder.endEncoding()
    command.commit()
    command.waitUntilCompleted()
    try require(command.status == .completed, "GPU command failed: \(String(describing: command.error))")
    let result = y.contents().bindMemory(to: Float.self, capacity: input.count)
    for i in input.indices {
        try require(result[i] == 2 * input[i] + 3, "GPU output differs from CPU reference at \(i)")
    }
    return ["passed": true, "elements_checked": input.count,
            "gpu_seconds": max(0, command.gpuEndTime - command.gpuStartTime)]
}

struct Fit {
    let weights: [Float], initialLoss: Float, finalLoss: Float, seconds: Double
}

func fit(_ inputs: [Float], _ labels: [Float], width: Int, steps: Int, rate: Float,
         on device: MTLDevice, queue: MTLCommandQueue) throws -> Fit {
    try require(MPSSupportsMTLDevice(device), "Metal Performance Shaders does not support this device")
    let count = labels.count
    let xShape = [NSNumber(value: count), NSNumber(value: width)]
    let wShape: [NSNumber] = [NSNumber(value: width), 1]
    let graph = MPSGraph()
    let x = graph.placeholder(shape: xShape, dataType: .float32, name: "features")
    let y = graph.placeholder(shape: [NSNumber(value: count), 1], dataType: .float32, name: "targets")
    let w = graph.placeholder(shape: wShape, dataType: .float32, name: "weights")
    let prediction = graph.matrixMultiplication(primary: x, secondary: w, name: nil)
    let error = graph.subtraction(prediction, y, name: nil)
    let loss = graph.mean(of: graph.square(with: error, name: nil), axes: [0, 1], name: "mse")
    guard let gradient = graph.gradients(of: loss, with: [w], name: nil)[w] else {
        throw ProbeError.failed("Autodiff did not produce a gradient")
    }
    let step = graph.multiplication(gradient, graph.constant(Double(rate), dataType: .float32), name: nil)
    let update = graph.subtraction(w, step, name: "sgd")
    let xBuffer = try makeBuffer(inputs, on: device)
    let yBuffer = try makeBuffer(labels, on: device)
    let wBuffer = try makeBuffer(Array(repeating: 0, count: width), on: device)
    let xData = MPSGraphTensorData(xBuffer, shape: xShape, dataType: .float32)
    let yData = MPSGraphTensorData(yBuffer, shape: [NSNumber(value: count), 1], dataType: .float32)
    var weights = MPSGraphTensorData(wBuffer, shape: wShape, dataType: .float32)
    let start = Date()
    var initialLoss: Float = 0
    for epoch in 0..<steps {
        weights = try autoreleasepool {
            let result = graph.run(with: queue, feeds: [x: xData, y: yData, w: weights],
                                   targetTensors: [loss, update], targetOperations: nil)
            guard let lossData = result[loss], let nextWeights = result[update] else {
                throw ProbeError.failed("Training output missing")
            }
            try require(nextWeights.device.metalDevice?.registryID == device.registryID &&
                        lossData.device.metalDevice?.registryID == device.registryID,
                        "Training results are not on the selected Metal device")
            let value = read(lossData, count: 1)[0]
            try require(value.isFinite, "Non-finite training loss")
            if epoch == 0 {
                initialLoss = value
                let cpuLoss = labels.reduce(0.0) { $0 + Double($1) * Double($1) } / Double(count)
                try require(abs(cpuLoss - Double(value)) < 0.0001, "Initial loss differs from CPU reference")
                let next = read(nextWeights, count: width)
                for j in 0..<width {
                    var cpuGradient = 0.0
                    for i in 0..<count { cpuGradient -= 2 * Double(labels[i]) * Double(inputs[i * width + j]) }
                    try require(abs(Double(next[j]) + Double(rate) * cpuGradient / Double(count)) < 0.0001,
                                "Autodiff/SGD differs from CPU reference")
                }
            }
            return nextWeights
        }
    }
    let final = graph.run(with: queue, feeds: [x: xData, y: yData, w: weights],
                          targetTensors: [loss], targetOperations: nil)
    guard let finalData = final[loss], finalData.device.metalDevice?.registryID == device.registryID
        else { throw ProbeError.failed("Final loss missing from selected Metal device") }
    let finalLoss = read(finalData, count: 1)[0]
    let learned = read(weights, count: width)
    try require(finalLoss.isFinite && learned.allSatisfy(\.isFinite), "Non-finite fitted model")
    return Fit(weights: learned, initialLoss: initialLoss, finalLoss: finalLoss, seconds: Date().timeIntervalSince(start))
}

func verifyTraining(on device: MTLDevice, queue: MTLCommandQueue) throws -> [String: Any] {
    let count = 512, truth: [Float] = [2, -3, 0.75]
    var inputs = [Float](), labels = [Float]()
    for i in 0..<count {
        let a = Float((i * 17) % 101) / 50 - 1
        let b = Float((i * 31) % 103) / 51 - 1
        inputs.append(contentsOf: [a, b, 1])
        labels.append(truth[0] * a + truth[1] * b + truth[2])
    }
    let model = try fit(inputs, labels, width: 3, steps: 200, rate: 0.1, on: device, queue: queue)
    try require(model.finalLoss < 0.00001, "Training did not converge")
    for j in truth.indices { try require(abs(model.weights[j] - truth[j]) < 0.005, "Learned coefficient is incorrect") }
    return ["passed": true, "backend": "MPSGraph on explicit Metal command queue",
            "model": "linear regression", "samples": count, "steps": 200,
            "initial_loss": model.initialLoss, "final_loss": model.finalLoss,
            "learned_weights": model.weights, "expected_weights": truth,
            "result_device_checked_each_step": true,
            "cpu_reference_checks": "initial loss and first gradient update",
            "elapsed_seconds": model.seconds]
}

struct Dataset: Decodable {
    let features: [[Float]], targets: [Float], steps: Int?

    func train(on device: MTLDevice, queue: MTLCommandQueue) throws -> [String: Any] {
        let n = features.count, d = features.first?.count ?? 0, iterations = steps ?? 200
        try require((2...8192).contains(n) && targets.count == n, "Expected 2...8192 rows and one target per row")
        try require((1...32).contains(d) && features.allSatisfy { $0.count == d && $0.allSatisfy(\.isFinite) }
                    && targets.allSatisfy(\.isFinite), "Expected 1...32 finite numeric features in each row and finite targets")
        try require((1...1000).contains(iterations), "steps must be between 1 and 1000")
        func stats(_ v: [Float]) -> (Double, Double) {
            let mean = v.reduce(0.0) { $0 + Double($1) } / Double(n)
            let sd = sqrt(v.reduce(0.0) { let x = Double($1) - mean; return $0 + x*x } / Double(n))
            return (mean, sd > 0 ? sd : 1)
        }
        let columns = (0..<d).map { j in stats(features.map { $0[j] }) }
        let (yMean,yScale) = stats(targets)
        var x = [Float](); x.reserveCapacity(n * (d+1))
        for row in features {
            for j in 0..<d { x.append(Float((Double(row[j]) - columns[j].0) / columns[j].1)) }
            x.append(1)
        }
        let y = targets.map { Float((Double($0) - yMean) / yScale) }
        // With unit-variance columns the Hessian's largest eigenvalue is at most 2*(d+1).
        let model = try fit(x, y, width: d+1, steps: iterations, rate: 0.5/Float(d+1), on: device, queue: queue)
        let slopes = (0..<d).map { Double(model.weights[$0]) * yScale / columns[$0].1 }
        let centerValue = yMean + yScale * Double(model.weights[d])
        var mse = 0.0
        for i in 0..<n {
            var delta = (centerValue - Double(targets[i])) / yScale
            for j in 0..<d { delta += slopes[j] * (Double(features[i][j])-columns[j].0) / yScale }
            mse += delta * delta / Double(n)
        }
        try require(abs(mse - Double(model.finalLoss)) < 0.0001, "Exported model loss differs from Metal result")
        return ["model":"linear regression", "samples":n, "steps":iterations, "weights":slopes,
                "feature_mean":columns.map { $0.0 }, "value_at_mean":centerValue,
                "initial_mse":Double(model.initialLoss)*yScale*yScale, "final_mse":mse*yScale*yScale]
    }
}

do {
    guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else {
        throw ProbeError.failed("No Metal device/command queue")
    }
    var result: [String: Any] = ["device":device.name, "backend":"Metal", "low_power":device.isLowPower,
                                 "cuda":false, "nvidia_driver_implemented":false]
    let args = Array(CommandLine.arguments.dropFirst())
    if args.isEmpty {
        result["metal_compute"] = try verifyMetal(on: device, queue: queue)
        result["training"] = try verifyTraining(on: device, queue: queue)
    } else if args.count == 2 && args[0] == "--fit" {
        let url = URL(fileURLWithPath: args[1])
        try require(try url.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile == true,
                    "Dataset must be a regular file")
        let input = try FileHandle(forReadingFrom: url)
        defer { try? input.close() }
        let limit = 4 * 1024 * 1024
        var bytes = Data()
        while bytes.count <= limit {
            guard let chunk = try input.read(upToCount: min(65536, limit+1-bytes.count)), !chunk.isEmpty else { break }
            bytes.append(chunk)
        }
        try require(bytes.count <= limit, "Dataset exceeds 4 MiB")
        result["training"] = try JSONDecoder().decode(Dataset.self, from: bytes).train(on: device, queue: queue)
    } else {
        throw ProbeError.failed("Usage: metal-training-probe [--fit DATA.json]")
    }
    let data = try JSONSerialization.data(withJSONObject: result, options: [.prettyPrinted, .sortedKeys])
    FileHandle.standardOutput.write(data)
    print()
} catch {
    FileHandle.standardError.write(Data("Probe failed: \(error)\n".utf8))
    exit(1)
}
