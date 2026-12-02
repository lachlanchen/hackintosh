#include "sgemm.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
void ok(cl_int status, const char* op) {
    if (status != CL_SUCCESS) throw std::runtime_error(std::string(op) + ": " + std::to_string(status));
}
template<class T, cl_int (*Free)(T)> struct Owned {
    T value = nullptr;
    ~Owned() { if (value) Free(value); }
    Owned() = default;
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
};
using Buffer = Owned<cl_mem, clReleaseMemObject>;

std::string deviceString(cl_device_id dev, cl_device_info key) {
    size_t len;
    ok(clGetDeviceInfo(dev, key, 0, nullptr, &len), "GPU string size");
    std::vector<char> value(len+1);
    ok(clGetDeviceInfo(dev, key, len, value.data(), nullptr), "GPU string");
    return std::string(value.data());
}

// Each work item owns one element; size_t arithmetic also covers padded leading dimensions.
constexpr char kernelText[] = R"CL(
__kernel void sgemm(__global const float *a, __global const float *b, __global float *c,
                    int k, int lda, int ldb, int ldc, int ta, int tb, float alpha, float beta) {
    size_t i=get_global_id(0), j=get_global_id(1), at=i+j*ldc;
    float value=0.0f;
    if (alpha != 0.0f && k > 0) {
        for (size_t p=0; p<(size_t)k; ++p)
            value += a[ta ? p+i*lda : i+p*lda] * b[tb ? j+p*ldb : p+j*ldb];
        value *= alpha;
    }
    c[at] = beta == 0.0f ? value : value + beta*c[at];
}
)CL";

size_t extent(int rows, int cols, int ld) {
    if (ld < std::max(rows, 1)) throw std::invalid_argument("invalid leading dimension");
    if (!rows || !cols) return 0;
    uint64_t last = uint64_t(cols-1)*ld+rows;
    if (last > std::numeric_limits<size_t>::max()/sizeof(float)) throw std::length_error("matrix size");
    return size_t(last);
}
}

namespace orchard {
Gpu::Gpu(Target target) {
    cl_uint count;
    ok(clGetPlatformIDs(0, nullptr, &count), "platform count");
    std::vector<cl_platform_id> platforms(count);
    if (count) ok(clGetPlatformIDs(count, platforms.data(), nullptr), "platforms");
    cl_device_id chosen = nullptr;
    for (auto platform : platforms) {
        cl_int s = clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, 0, nullptr, &count);
        if (s == CL_DEVICE_NOT_FOUND) continue;
        ok(s, "GPU count");
        std::vector<cl_device_id> devices(count);
        ok(clGetDeviceIDs(platform, CL_DEVICE_TYPE_GPU, count, devices.data(), nullptr), "GPU list");
        for (auto dev : devices) {
            cl_uint vendor;
            ok(clGetDeviceInfo(dev, CL_DEVICE_VENDOR_ID, sizeof(vendor), &vendor, nullptr), "vendor");
            auto label=deviceString(dev, CL_DEVICE_NAME), maker=deviceString(dev, CL_DEVICE_VENDOR);
            // Apple's OpenCL vendor ID is not necessarily the PCI vendor ID.
            bool intel=vendor==0x8086 || maker=="Intel Inc." || maker=="Intel Corporation";
            bool nvidia=vendor==0x10de || maker=="NVIDIA" || maker=="NVIDIA Corporation";
            if (target == Target::IntelValidation ? intel :
                (nvidia && label.find("GTX 1060") != std::string::npos)) {
                if (chosen) throw std::runtime_error("ambiguous target GPUs");
                chosen=dev; name_=label;
            }
        }
    }
    if (!chosen) throw std::runtime_error(target == Target::GTX1060 ?
        "GTX 1060 OpenCL GPU unavailable; no fallback" : "Intel validation GPU unavailable");
    try {
        cl_int s;
        context_=clCreateContext(nullptr, 1, &chosen, nullptr, nullptr, &s); ok(s, "context");
        queue_=clCreateCommandQueue(context_, chosen, 0, &s); ok(s, "queue");
        const char* source=kernelText;
        program_=clCreateProgramWithSource(context_, 1, &source, nullptr, &s); ok(s, "program");
        s=clBuildProgram(program_, 1, &chosen, "-cl-std=CL1.2", nullptr, nullptr);
        if (s != CL_SUCCESS) {
            size_t n=0;
            clGetProgramBuildInfo(program_,chosen,CL_PROGRAM_BUILD_LOG,0,nullptr,&n);
            std::vector<char> log(n+1);
            if (n) clGetProgramBuildInfo(program_,chosen,CL_PROGRAM_BUILD_LOG,n,log.data(),nullptr);
            throw std::runtime_error(std::string("OpenCL build: ")+log.data());
        }
    } catch (...) { release(); throw; }
}
void Gpu::release() {
    if (program_) clReleaseProgram(program_);
    if (queue_) clReleaseCommandQueue(queue_);
    if (context_) clReleaseContext(context_);
}
Gpu::~Gpu() { release(); }

void Gpu::sgemm(Shape d, float alpha, const std::vector<float>& a, const std::vector<float>& b,
                float beta, std::vector<float>& c) {
    if (std::min({d.m,d.n,d.k}) < 0) throw std::invalid_argument("negative dimensions");
    size_t na=extent(d.transposeA?d.k:d.m,d.transposeA?d.m:d.k,d.lda);
    size_t nb=extent(d.transposeB?d.n:d.k,d.transposeB?d.k:d.n,d.ldb);
    size_t nc=extent(d.m,d.n,d.ldc);
    if (!nc) return;
    if (!d.k || !alpha) na=nb=0;
    if (a.size()<na || b.size()<nb || c.size()<nc) throw std::invalid_argument("short matrix");
    cl_int s;
    float dummy=0;
    auto buffer = [&](Buffer& out, const float* data, size_t n, cl_mem_flags flags) {
        out.value=clCreateBuffer(context_,flags|CL_MEM_COPY_HOST_PTR,std::max<size_t>(n,1)*sizeof(float),
            n?const_cast<float*>(data):&dummy,&s);
        ok(s,"buffer");
    };
    Buffer av,bv,cv;
    buffer(av,a.data(),na,CL_MEM_READ_ONLY); buffer(bv,b.data(),nb,CL_MEM_READ_ONLY);
    buffer(cv,c.data(),nc,CL_MEM_READ_WRITE);
    Owned<cl_kernel,clReleaseKernel> kernel;
    kernel.value=clCreateKernel(program_,"sgemm",&s); ok(s,"kernel");
    cl_uint idx=0;
    auto arg=[&](const auto& v){ ok(clSetKernelArg(kernel.value,idx++,sizeof(v),&v),"kernel argument"); };
    arg(av.value);arg(bv.value);arg(cv.value);arg(d.k);arg(d.lda);arg(d.ldb);arg(d.ldc);
    arg(cl_int(d.transposeA));arg(cl_int(d.transposeB));arg(alpha);arg(beta);
    const size_t global[]={size_t(d.m),size_t(d.n)};
    ok(clEnqueueNDRangeKernel(queue_,kernel.value,2,nullptr,global,nullptr,0,nullptr,nullptr),"dispatch");
    ok(clEnqueueReadBuffer(queue_,cv.value,CL_TRUE,0,nc*sizeof(float),c.data(),0,nullptr,nullptr),"readback");
}
}
