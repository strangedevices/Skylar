# Copies the en-GB Pico voice blobs from the esp-picotts submodule into the
# project root before each build, under the names esp_picotts.c expects.
import shutil, os
Import("env")
root = env["PROJECT_DIR"]
lang = os.path.join(root, "..", "third_party", "esp-picotts", "pico", "lang")
for src, dst in (("en-GB_ta.bin", "picotts_ta.bin"), ("en-GB_kh0_sg.bin", "picotts_sg.bin")):
    s, d = os.path.join(lang, src), os.path.join(root, dst)
    if not os.path.exists(d) or os.path.getmtime(s) > os.path.getmtime(d):
        shutil.copyfile(s, d)
        print("picotts: copied", src, "->", dst)
