# Local regression training on macOS

**December 21, 2026, 24G720, plain internal macOS.** The rebuilt test
checked 4,096 values on the Intel Metal device. The 512-row regression
completed 200 MPSGraph updates in 0.55 s, with loss going from 4.739
to 1.23e-11. The separate six-row example below also passed. The
GTX preflight did not find a GP106 endpoint on this boot. None of these
numbers are NVIDIA or CUDA results.

The [plain-boot display incident](references/STALLS.md#intel-display-watchdog)
began before that run. On the i7-8650U and build 24G720 the Metal and
SGEMM scripts now sample the Intel graphics log first and stop on a
recovery error or incomplete sample. This is a precaution, not a fix for
the underlying driver. Do not launch compute after a graphics fault.

From the project directory, build and fit the [example dataset](../gpu/examples/linear.json):

```sh
bash scripts/test_gpu.sh --fit gpu/examples/linear.json
```

Fit your own local JSON file through the same checked wrapper. Its
diagnostics go to stderr. Use a new output path; a shell redirection
truncates an existing file even if the check fails:

```sh
bash scripts/test_gpu.sh --fit data.json > model.json
```

Use distinct input and output paths. Input is a JSON object with a numeric
`features` matrix and a `targets` vector with one number per row. Optional
`steps` defaults to 200 (1 to 1,000). This small full-batch trainer accepts
2 to 8,192 rows, 1 to 32 features and up to 4 MiB of input. No data is uploaded.
The model is least-squares linear regression, not a neural-network framework.

To predict for a row in the same feature order, use the exported `training`
object: `value_at_mean + sum(weights[j] * (row[j] - feature_mean[j]))`.
Centering keeps offsets out of the optimization. A constant feature gets a
zero slope. The reported MSE is in squared target units on the training set;
it is not a held-out accuracy estimate. Check MSE and evaluate on separate
data before using the model.

On the Surface's `normal.cfg` boot, the example's two fitted slopes were
2.00000023 and -2.99999990. The unseen row `[1.5, 17]` predicted -47.25 to
four decimal places. The integration checks also cover a constant target,
invalid shapes and invalid numeric input. These developer tests use the
raw binary, so check the display first on the Surface:

```sh
./orchard graphics && python3 tests/metal_fit.py -v
```

The trainer selects the system Metal device, runs autodiff on an explicit
command queue, checks the result device at each step, and compares the first
gradient and exported loss with independent CPU arithmetic. The verified GPU
on this boot was Intel. It did not enumerate the GTX 1060 or execute CUDA.
