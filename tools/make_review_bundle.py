import itertools
import os
import zipfile

out = "review_bundle_shaders_src.zip"
files = ["CMakeLists.txt", "CMakePresets.json", "CODE_REVIEW_INDEX.md"]
for root, _dirs, names in itertools.chain(os.walk("shaders"), os.walk("src")):
    for name in names:
        files.append(os.path.join(root, name).replace(os.sep, "/"))

with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for path in files:
        z.write(path, path)
print(len(files), "files ->", out)
