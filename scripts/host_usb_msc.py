from pathlib import Path

Import("env")

# The USB disk host tests: the Bulk-Only Transport from vendor/ as the device build adds it
# (scripts/build.py), with the project's usbd_conf.h from include/. The layers around it are the test's.
root = Path(env.subst("$PROJECT_DIR"))
env.BuildSources(env.subst("$BUILD_DIR/vendor/usb_msc"), str(root / "vendor/usb/Class/MSC/Src"),
                 src_filter=["+<usbd_msc_bot.c>"])
