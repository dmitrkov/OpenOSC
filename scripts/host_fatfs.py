from pathlib import Path

Import("env")

# The storage host tests: FatFs from vendor/ as the device build adds it (scripts/build.py), with the
# project's ffconf.h from include/.
root = Path(env.subst("$PROJECT_DIR"))
env.Append(CPPPATH=[str(root / "vendor/fatfs")])
env.BuildSources(env.subst("$BUILD_DIR/vendor/fatfs"), str(root / "vendor/fatfs"),
                 src_filter=["+<ff.c>", "+<ffunicode.c>"])
