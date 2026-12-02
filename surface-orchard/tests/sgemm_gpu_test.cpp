#include "../gpu/sgemm.hpp"
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

int main(int argc, char** argv) {
    bool intel = argc == 2 && std::string(argv[1]) == "--intel-validation";
    if (argc != 1 && !intel) return 2;
    try {
        orchard::Gpu gpu(intel ? orchard::Target::IntelValidation : orchard::Target::GTX1060);
        int cases=0;
        for (bool ta : {false,true}) for (bool tb : {false,true})
        for (float alpha : {0.0f,-0.5f}) for (float beta : {0.0f,1.5f})
        for (int k : {0,7}) {
            int m=5, n=3, lda=(ta?k:m)+2, ldb=(tb?n:k)+1, ldc=m+3;
            std::vector<float> a(lda*(ta?m:k)), b(ldb*(tb?k:n)), c(ldc*n,17);
            for (size_t i=0;i<a.size();++i) a[i]=(int(i%13)-5)*0.25f;
            for (size_t i=0;i<b.size();++i) b[i]=(int(i%9)-4)*0.5f;
            if (!beta) for (int j=0;j<n;++j) for(int i=0;i<m;++i)
                c[i+j*ldc]=std::numeric_limits<float>::quiet_NaN();
            if (!alpha) {a.clear(); b.clear();}
            auto want=c;
            for (int j=0;j<n;++j) for (int i=0;i<m;++i) {
                double sum=0;
                if (alpha) for(int p=0;p<k;++p)
                    sum += double(a.at(ta?p+i*lda:i+p*lda))*b.at(tb?j+p*ldb:p+j*ldb);
                want[i+j*ldc]=float(alpha*sum+(beta?beta*c[i+j*ldc]:0));
            }
            gpu.sgemm({m,n,k,lda,ldb,ldc,ta,tb},alpha,a,b,beta,c);
            if (want != c) throw std::runtime_error("GPU/reference mismatch (including padding)");
            ++cases;
        }
        std::vector<float> v(1);
        bool rejected=false;
        try {gpu.sgemm({2,2,2,2,2,2,false,false},1,v,v,1,v);}
        catch(const std::invalid_argument&) {rejected=true;}
        if (!rejected) throw std::runtime_error("short matrix accepted");
        std::printf("PASS %s: %d SGEMM cases on %s; short buffer rejected\n",
                    intel?"Intel validation (not CUDA)":"GTX 1060 OpenCL (not CUDA)",cases,gpu.name().c_str());
        return 0;
    } catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
