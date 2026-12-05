"""Overgrowth Online package (public test builds): dist/OvergrowthOnline_<version>/ and its zip.

    python -I Tools/package/make_package.py [--build Build_steam/Release] [--name suffix]

Contents:
  OvergrowthOnline/ the exe and its DLLs (+ the VC++ runtime), steam_appid.txt,
                    our Data overlay (Scripts, GLSL, VulkanShaders, root files), licences
  launcher/         Overgrowth.exe (the stand-in Steam starts)
  mod/overhaul/     the optional Overhaul mod from this checkout
  install.bat, uninstall.bat (+ .ps1), README.txt
Never any game assets: those come from the player's own Overgrowth.
"""
import glob
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
MOD = os.path.join(ROOT, "mod", "overgrowth-online")

args = sys.argv[1:]
build = ROOT + "/" + (args[args.index("--build") + 1] if "--build" in args else "Build_steam/Release")
suffix = args[args.index("--name") + 1] if "--name" in args else ""
version = re.search(r"<Version>([^<]+)</Version>", open(MOD + "/mod.xml", encoding="utf-8").read()).group(1)
name = f"OvergrowthOnline_{version}{suffix}"
out = f"{ROOT}/dist/{name}"

if os.path.isdir(out):
    shutil.rmtree(out)
os.makedirs(out + "/OvergrowthOnline")
online = out + "/OvergrowthOnline"

# The exe and its runtime files
for f in ["OvergrowthOnline.exe", "steam_appid.txt"] + [os.path.basename(p) for p in glob.glob(build + "/*.dll")]:
    shutil.copy2(f"{build}/{f}", online)
# The Vulkan renderer's run-time shader compiler (loaded only when a program isn't in a
# SPIR-V build: on Vulkan, all of them), from the Vulkan SDK
sdk_bin = (os.environ.get("VULKAN_SDK") or "R:/CoreFXProject/VulkanSDK") + "/Bin"
for f in ["glslang.dll", "glslang-default-resource-limits.dll"]:
    shutil.copy2(f"{sdk_bin}/{f}", online)
crt = sorted(glob.glob("R:/vs/VC/Redist/MSVC/*/x64/Microsoft.VC143.CRT"))[-1]
for f in ["msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll"]:
    shutil.copy2(f"{crt}/{f}", online)

# Our Data overlay: scripts, shaders and the small files at the top
for d in ["Scripts", "GLSL", "Mods/og-online-scaling", "Mods/og-online-progression", "Mods/og-online-survival", "Mods/og-online-deathmatch", "Mods/og-online-ctf"]:
    shutil.copytree(f"{ROOT}/Data/{d}", f"{online}/Data/{d}", ignore=shutil.ignore_patterns("*.bytecode"))
for f in os.listdir(ROOT + "/Data"):
    if os.path.isfile(f"{ROOT}/Data/{f}"):
        shutil.copy2(f"{ROOT}/Data/{f}", f"{online}/Data/{f}")

# The Vulkan renderer's programs, compiled ahead (scenarios vk_pipeline_seed, then
# vk_shader_cache): a first Vulkan load compiles only what isn't among them (mods'
# shaders). Built from the shaders as they are now, or the package isn't made
cache = ROOT + "/test/vk_shader_cache"
if not os.path.isdir(cache) or not os.listdir(cache):
    sys.exit("No Vulkan shader cache: run  python -I Tools/ogmp.py run vk_shader_cache")
newest_shader = max(os.path.getmtime(os.path.join(dp, f)) for dp, _, fs in os.walk(ROOT + "/Data/GLSL") for f in fs)
cache_time = min(os.path.getmtime(os.path.join(cache, d, "program.txt")) for d in os.listdir(cache))
# (OGMP_STALE_CACHE=1: a test build, the cache as it is. Its programs are keyed by their
# sources' hash, so a changed shader misses it and the game compiles it on its first load)
stale_ok = os.environ.get("OGMP_STALE_CACHE") == "1"
if newest_shader > cache_time:
    if not stale_ok:
        sys.exit("The Vulkan shader cache is older than Data/GLSL: run  python -I Tools/ogmp.py run vk_shader_cache")
    print("Test build: the Vulkan shader cache is older than Data/GLSL (changed shaders compile on first load)")
shutil.copytree(cache, f"{online}/Data/VulkanShaders")
# ... and the pipelines recorded on the test levels (scenario vk_pipeline_seed), made
# ahead from a first load on
seed = ROOT + "/test/vk_pipeline_seed.txt"
if not os.path.exists(seed):
    sys.exit("No Vulkan pipeline list: run  python -I Tools/ogmp.py run vk_pipeline_seed")
if os.path.getmtime(seed) > cache_time and not stale_ok:
    sys.exit("The Vulkan shader cache is older than the pipeline list (its programs aren't all in it): run vk_shader_cache")
shutil.copy2(seed, f"{online}/Data/VulkanShaders/pipelines.txt")

# Licences: the engine (Apache-2.0), the libraries shipped as DLLs and the ones compiled in
os.makedirs(online + "/licenses")
shutil.copy2(ROOT + "/LICENSE", online + "/LICENSE.txt")
for lib, src in [("SDL2", "SDL2-2.0.20/COPYING.txt"), ("SDL2_net", "SDL2_net-2.0.1/COPYING.txt"),
                 ("OpenAL-soft", "openal-soft-1.18.2-bin/COPYING"), ("libogg", "libogg-1.3.3/COPYING"),
                 ("libvorbis", "libvorbis-1.3.6/COPYING"), ("openvr", "openvr-master/LICENSE"),
                 # (compiled in: the Vulkan renderer's loader and allocator, MIT)
                 ("volk", "volk-1.4.350/LICENSE.md"), ("VulkanMemoryAllocator", "vma-3.3.0/LICENSE.txt"),
                 # (compiled in: the rest whose licences want their notice in binary copies)
                 ("imgui", "imgui-1.85/LICENSE.txt"), ("FreeType", "freetype-2.12.1/docs/FTL.TXT"),
                 ("FreeType-BDF", "freetype-2.12.1/src/bdf/README"), ("FreeType-PCF", "freetype-2.12.1/src/pcf/README"),
                 ("glm", "glm-0.9.4.2/copying.txt"), ("jsoncpp", "jsoncpp-0.y.z/LICENSE"),
                 ("tut-framework", "tut-framework/LICENSE"), ("OculusSDK", "ovr_sdk_win_1.12.0_public/OculusSDK/LICENSE.txt")]:
    shutil.copy2(f"{ROOT}/Libraries/{src}", f"{online}/licenses/{lib}.txt")
# (compiled in, notices kept here: their text is only in a source header, or zstd's LICENSE is empty in the tree)
for lib in ["implot", "tclap", "zstd", "tween", "FastQuadricMeshSimplification", "Triangle", "glslang"]:
    shutil.copy2(f"{HERE}/licenses/{lib}.txt", f"{online}/licenses/{lib}.txt")
shutil.copy2(HERE + "/THIRD_PARTY.txt", online + "/licenses/THIRD_PARTY.txt")
# The upscalers' runtimes (a build with DLSS_SDK / FIDELITYFX_SDK: CMake put them beside the
# exe, the DLLs went out with the rest above) and their licences
for dll, lic, notice in [("nvngx_dlss.dll", "nvngx_dlss_LICENSE.txt", "NVIDIA-DLSS"),
                         ("nvngx_dlssd.dll", "nvngx_dlss_LICENSE.txt", "NVIDIA-DLSS"),  # (Ray Reconstruction: the DLSS SDK's)
                         ("NRD.dll", "NRD_LICENSE.txt", "NVIDIA-NRD"),  # (the ray tracing's denoisers: NRD_SDK)
                         ("amd_fidelityfx_vk.dll", "amd_fidelityfx_LICENSE.txt", "AMD-FidelityFX")]:
    if os.path.exists(f"{build}/{dll}"):
        if not os.path.exists(f"{build}/{lic}"):
            sys.exit(f"{dll} without its licence ({lic}) in {build}: build again with the SDK")
        shutil.copy2(f"{build}/{lic}", f"{online}/licenses/{notice}.txt")

# The launcher, the mod, the installer
os.makedirs(out + "/launcher")
shutil.copy2(ROOT + "/Build/launcher/Overgrowth.exe", out + "/launcher/Overgrowth.exe")
shutil.copytree(MOD, out + "/mod/overhaul")
for f in ["install.bat", "install.ps1", "uninstall.bat", "uninstall.ps1", "find_game.ps1"]:
    shutil.copy2(f"{HERE}/{f}", out)
readme = open(f"{HERE}/README.txt", encoding="utf-8", newline="").read().replace("{VERSION}", version)
open(f"{out}/README.txt", "w", encoding="utf-8", newline="").write(readme)  # (its version filled in)

zip_path = shutil.make_archive(f"{ROOT}/dist/{name}", "zip", f"{ROOT}/dist", name)
size = sum(os.path.getsize(os.path.join(dp, f)) for dp, _, fs in os.walk(out) for f in fs)
print(f"{out}  ({size / 1e6:.1f} MB)\n{zip_path}  ({os.path.getsize(zip_path) / 1e6:.1f} MB)")
