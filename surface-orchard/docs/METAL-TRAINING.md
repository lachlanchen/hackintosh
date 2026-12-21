# Local regression training on macOS

**December 21, 2026, 24G720, plain internal macOS.** The rebuilt test
checked 4,096 values on the Intel Metal device. The 512-row regression
completed 200 MPSGraph updates in 0.55 s, with loss going from 4.739
to 1.23e-11. The separate six-row example below also passed. The
GTX preflight did not find a GP106 endpoint on this boot. None of these
numbers are NVIDIA or CUDA results.

From the project directory, build and fit the [example dataset](../gpu/examples/linear.json):

```sh
bash scripts/test_gpu.sh --fit gpu/examples/linear.json
```

Then fit your own local JSON file without recompiling:

```sh
./build/metal-training-probe --fit data.json > model.json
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
invalid shapes and invalid numeric input:

```sh
python3 tests/metal_fit.py -v
```

The trainer selects the system Metal device, runs autodiff on an explicit
command queue, checks the result device at each step, and compares the first
gradient and exported loss with independent CPU arithmetic. The verified GPU
on this boot was Intel. It did not enumerate the GTX 1060 or execute CUDA.
