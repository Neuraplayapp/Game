"""Download Khronos Sponza glTF assets into assets/Sponza."""
import json
import os
import urllib.request

API = "https://api.github.com/repos/KhronosGroup/glTF-Sample-Assets/contents/Models/Sponza/glTF?per_page=100"


def fetch(url, dest):
    req = urllib.request.Request(url, headers={"User-Agent": "vk_triangle-asset-fetch"})
    with urllib.request.urlopen(req) as response, open(dest, "wb") as out:
        out.write(response.read())


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    outdir = os.path.join(root, "assets", "Sponza")
    os.makedirs(outdir, exist_ok=True)
    req = urllib.request.Request(API, headers={"User-Agent": "vk_triangle-asset-fetch"})
    with urllib.request.urlopen(req) as response:
        items = json.load(response)
    for item in items:
        if item.get("type") != "file":
            continue
        dest = os.path.join(outdir, item["name"])
        if os.path.exists(dest) and os.path.getsize(dest) == item["size"]:
            continue
        print("download", item["name"], item["size"])
        fetch(item["download_url"], dest)
    print("done")


if __name__ == "__main__":
    main()
