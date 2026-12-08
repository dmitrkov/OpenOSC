from pathlib import Path

Import("env")

# The USB disk host tests: the Bulk-Only Transport and the SCSI layer from vendor/ as the device build
# adds them (scripts/build.py), with the project's usbd_conf.h from include/. The bus and the storage
# around them are the test's.
root = Path(env.subst("$PROJECT_DIR"))
env.BuildSources(env.subst("$BUILD_DIR/vendor/usb_msc"), str(root / "vendor/usb/Class/MSC/Src"),
                 src_filter=["+<usbd_msc_bot.c>", "+<usbd_msc_scsi.c>", "+<usbd_msc_data.c>"])
