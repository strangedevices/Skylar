# Adds the upstream esp-picotts include paths (absolute) for this library's
# translation units. Run by PlatformIO via library.json "extraScript".
import os
Import("env")
here = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else os.getcwd()
upstream = os.path.abspath(os.path.join(here, "..", "..", "third_party", "esp-picotts"))
env.Append(CPPPATH=[upstream, os.path.join(upstream, "pico", "lib")])
print("picotts: upstream at", upstream)
