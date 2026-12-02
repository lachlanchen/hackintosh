#pragma once
#include <OpenCL/opencl.h>
#include <cstdint>
#include <string>
#include <vector>

namespace orchard {
enum class Target { GTX1060, IntelValidation };
struct Shape {
    int32_t m, n, k, lda, ldb, ldc;
    bool transposeA, transposeB;
};
// Host buffers; column-major indexing and N/T semantics as in cuBLAS SGEMM.
// This is a source-level adapter, not the CUDA ABI or a Pascal device driver.
class Gpu {
public:
    explicit Gpu(Target target);
    ~Gpu();
    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;
    const std::string& name() const { return name_; }
    void sgemm(Shape shape, float alpha, const std::vector<float>& a,
               const std::vector<float>& b, float beta, std::vector<float>& c);
private:
    void release();
    std::string name_;
    cl_context context_ = nullptr;
    cl_command_queue queue_ = nullptr;
    cl_program program_ = nullptr;
};
}
