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

// A deliberately small training proof using Apple's autodiff and GPU command queue.
// This demonstrates local training; it does not implement CUDA or a general ML framework.
func verifyTraining(on device: MTLDevice, queue: MTLCommandQueue) throws -> [String: Any] {
    try require(MPSSupportsMTLDevice(device), "Metal Performance Shaders does not support this device")
    let count = 512
    let truth: [Float] = [2, -3, 0.75]
    var inputs = [Float]()
    var labels = [Float]()
    for i in 0..<count {
        let a = Float((i * 17) % 101) / 50 - 1
        let b = Float((i * 31) % 103) / 51 - 1
        inputs.append(contentsOf: [a, b, 1])
        labels.append(truth[0] * a + truth[1] * b + truth[2])
    }
    let graph = MPSGraph()
    let x = graph.placeholder(shape: [NSNumber(value: count), 3], dataType: .float32, name: "features")
    let y = graph.placeholder(shape: [NSNumber(value: count), 1], dataType: .float32, name: "targets")
    let w = graph.placeholder(shape: [3, 1], dataType: .float32, name: "weights")
    let prediction = graph.matrixMultiplication(primary: x, secondary: w, name: nil)
    let error = graph.subtraction(prediction, y, name: nil)
    let loss = graph.mean(of: graph.square(with: error, name: nil), axes: [0, 1], name: "mse")
    guard let gradient = graph.gradients(of: loss, with: [w], name: nil)[w] else {
        throw ProbeError.failed("Autodiff did not produce a gradient")
    }
    let learningRate: Float = 0.1
    let step = graph.multiplication(gradient, graph.constant(Double(learningRate), dataType: .float32), name: nil)
    let update = graph.subtraction(w, step, name: "sgd")
    let xBuffer = try makeBuffer(inputs, on: device)
    let yBuffer = try makeBuffer(labels, on: device)
    let wBuffer = try makeBuffer([0, 0, 0], on: device)
    let xData = MPSGraphTensorData(xBuffer, shape: [NSNumber(value: count), 3], dataType: .float32)
    let yData = MPSGraphTensorData(yBuffer, shape: [NSNumber(value: count), 1], dataType: .float32)
    var weights = MPSGraphTensorData(wBuffer, shape: [3, 1], dataType: .float32)
    let start = Date()
    var initialLoss: Float = 0
    for epoch in 0..<200 {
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
                let cpuLoss = labels.reduce(Float(0)) { $0 + $1 * $1 } / Float(count)
                try require(abs(cpuLoss - value) < 0.0001, "Initial loss differs from CPU reference")
                let next = read(nextWeights, count: 3)
                for j in 0..<3 {
                    var cpuGradient: Float = 0
                    for i in 0..<count { cpuGradient += -2 * labels[i] * inputs[i * 3 + j] / Float(count) }
                    try require(abs(next[j] + learningRate * cpuGradient) < 0.0001,
                                "Autodiff/SGD differs from CPU reference")
                }
            }
            return nextWeights
        }
    }
    let final = graph.run(with: queue, feeds: [x: xData, y: yData, w: weights],
                          targetTensors: [loss], targetOperations: nil)
    guard let finalData = final[loss] else { throw ProbeError.failed("Final loss missing") }
    let finalLoss = read(finalData, count: 1)[0]
    let learned = read(weights, count: 3)
    try require(finalLoss.isFinite && finalLoss < 0.00001, "Training did not converge")
    for j in 0..<3 { try require(abs(learned[j] - truth[j]) < 0.005, "Learned coefficient is incorrect") }
    return ["passed": true, "backend": "MPSGraph on explicit Metal command queue",
            "model": "linear regression", "samples": count, "steps": 200,
            "initial_loss": initialLoss, "final_loss": finalLoss,
            "learned_weights": learned, "expected_weights": truth,
            "result_device_checked_each_step": true,
            "cpu_reference_checks": "initial loss and first gradient update",
            "elapsed_seconds": Date().timeIntervalSince(start)]
}

do {
    guard let device = MTLCreateSystemDefaultDevice(), let queue = device.makeCommandQueue() else {
        throw ProbeError.failed("No Metal device/command queue")
    }
    let compute = try verifyMetal(on: device, queue: queue)
    let training = try verifyTraining(on: device, queue: queue)
    let result: [String: Any] = ["device": device.name, "low_power": device.isLowPower,
                               "metal_compute": compute, "training": training,
                               "cuda": false, "nvidia_driver_implemented": false]
    let data = try JSONSerialization.data(withJSONObject: result, options: [.prettyPrinted, .sortedKeys])
    FileHandle.standardOutput.write(data)
    print()
} catch {
    FileHandle.standardError.write(Data("Probe failed: \(error)\n".utf8))
    exit(1)
}
