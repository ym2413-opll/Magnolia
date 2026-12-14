Import("env")
import json
import os
import shutil


def generate_flasher_args(source, target, env):
    build_dir = env.subst("$BUILD_DIR")
    board = env.BoardConfig()

    mcu = board.get("build.mcu", "esp32s3")
    flash_size = board.get("upload.flash_size", "16MB")
    f_flash = str(board.get("build.f_flash", "80000000L"))
    if f_flash.startswith("80"):
        flash_freq = "80m"
    elif f_flash.startswith("40"):
        flash_freq = "40m"
    else:
        flash_freq = "40m"

    flash_mode = "dio"
    flash_files = {}

    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        src_path = env.subst(str(path))
        filename = os.path.basename(src_path)
        dst_path = os.path.join(build_dir, filename)
        if os.path.abspath(src_path) != os.path.abspath(dst_path):
            shutil.copy2(src_path, dst_path)
        flash_files[str(offset)] = filename

    app_offset = env.subst("$ESP32_APP_OFFSET") or "0x10000"
    app_filename = os.path.basename(str(target[0]))
    flash_files[app_offset] = app_filename

    args = {
        "write_flash_args": [
            "--flash_mode", flash_mode,
            "--flash_size", flash_size,
            "--flash_freq", flash_freq,
        ],
        "flash_settings": {
            "flash_mode": flash_mode,
            "flash_size": flash_size,
            "flash_freq": flash_freq,
        },
        "flash_files": flash_files,
        "bootloader": {
            "offset": "0x0",
            "file": "bootloader.bin",
            "encrypted": "false",
        },
        "partition-table": {
            "offset": "0x8000",
            "file": "partitions.bin",
            "encrypted": "false",
        },
        "app": {
            "offset": app_offset,
            "file": app_filename,
            "encrypted": "false",
        },
        "extra_esptool_args": {
            "after": "hard_reset",
            "before": "default_reset",
            "stub": True,
            "chip": mcu,
        },
    }

    out_path = os.path.join(build_dir, "flasher_args.json")
    with open(out_path, "w", encoding="utf-8") as f:
        json.dump(args, f, indent=2)
    print(f"Generated {out_path}")


env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", generate_flasher_args)
