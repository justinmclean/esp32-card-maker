# PlatformIO extra script: adds a "upload_model" target that flashes model/model.bin
# 0x750000 into the custom "model" partition (see partitions.csv), after the other models.
#   pio run -t upload_model
Import("env")
import os

MODEL_OFFSET = "0x8E0000"   # 0x750000 into the model partition: after the recipe, bard, cocktail and sprite models
model_path = os.path.join(env.subst("$PROJECT_DIR"), "model", "model.bin")

def upload_model(source, target, env):
    if not os.path.isfile(model_path):
        print("model/model.bin not found")
        env.Exit(1)
    env.AutodetectUploadPort()
    cmd = ('"$UPLOADER" --chip esp32s3 --port "$UPLOAD_PORT" --baud 921600 '
           'write_flash %s "%s"' % (MODEL_OFFSET, model_path))
    return env.Execute(env.VerboseAction(cmd, "Flashing model.bin to " + MODEL_OFFSET))

env.AddCustomTarget("upload_model", None, upload_model,
                    title="Upload model", description="Flash model.bin to the model partition")
