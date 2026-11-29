# app_person_detect

This component owns the ESP-DL PICO model used by the P0 fixed
image probe and the P1A Mosaico camera task. It accepts one caller-owned packed
RGB888 or BGR888 frame at a time and
copies bounded person boxes into caller-owned storage. It does not own the
camera, display, servo, motor task, network session or upload path.

The fixed-image probe or `app_vision` owner loads, validates, runs and releases
the model from its own task. Both probes are disabled
in the normal application profile. The P1A profile owns the left H2 camera;
the detector itself has no camera lifecycle authority.

The model tensor is 224 x 224 RGB; ESP-DL resizes the supplied frame and maps
the resulting boxes to its original dimensions. PPA RGB888 memory is packed
BGR and must use `app_person_detect_run_bgr888`. The implementation is a
single-owner API: call it from the camera/vision task, do not call `run` from an
ISR, and stop the owner before destroying the handle. `results` must hold at
least `capacity` entries and remains owned by the caller.

Creation loads the embedded PICO S8 model with Flash weights and `param_copy=false`.
The effective build disables PSRAM XiP relocation, leaving code, fonts and weights
in Flash. The adapter checks `is_built()`, input dimensions/type/data and output
data before constructing the official image preprocessor and Pico postprocessor.
Allocation failure returns `ESP_ERR_NO_MEM` with a null output handle; partial
construction releases postprocessor, preprocessor and model in that order. This
avoids the upstream lazy wrapper's null input access after an arena failure.
Thresholds, stride configuration, preprocessing and box mapping match the official
PICO wrapper. A run
is synchronous and retains no frame or results pointer after returning.
Destroy only after all runs finish. The caller serializes all operations on
one handle and owns input lifetime through the entire call. The API validates
arguments and returns ESP-IDF error codes; model execution has no cancellation
or caller timeout. P1A logs measured inference time separately from capture.

`model.compile_req.yml` registers this fixed model's six operators and the S31
S8 convolution kernel family through ESP-DL's compile-requirement API. ESP-SR
registers its speech requirements separately; ESP-DL must compile their union.
The legacy EDL2 model has no exported kernel list, so the complete target S8
family is retained. Configure verifies the fixed model hash and coverage before
building. `tools/quality/check_vision_requirements.py --build-dir <build>` also
checks the effective generated header; changing the model requires a new audit.
