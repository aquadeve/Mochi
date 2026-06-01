#!/usr/bin/env python3
"""Patch a Gear VR APK with the VrApi -> GVR PoC runtime.

The patch is intentionally reversible: the input APK is never modified.
Per-ABI libvrapi.so, private libgvx.so, and isolated libgvrshimbridge.so
binaries are injected only for ABIs already present in the source APK unless
--add-abi is supplied. Existing app-owned libgvr.so files are preserved.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

SUPPORTED_ABIS = ("armeabi-v7a", "arm64-v8a")
SIGNATURE_SUFFIXES = (".RSA", ".DSA", ".EC", ".SF", ".MF")
ANDROID_NS = "http://schemas.android.com/apk/res/android"
DAYDREAM_VR_LISTENER = "com.google.vr.vrcore/com.google.vr.vrcore.common.VrCoreListenerService"

# Known high-value activities for popular patched APKs.
# These are the ones most likely to need --vr-activity for headset panel routing.
KNOWN_VR_ACTIVITIES = {
    "com.oculus.vrshell": [".MainActivity"],
    "com.oculus.systemactivities": ["com.oculus.systemactivities.PlatformActivity"],
    "com.oculus.horizon": [".main.MainActivity", "com.oculus.horizon.main.MainActivity"],
    "com.samsung.android.hmt.vrsystem": [
        ".activity.DialogVrActivity",
        ".activity.PermissionGuideActivity",
    ],
}


def android_sdk_root() -> Path | None:
    for name in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        if os.environ.get(name):
            return Path(os.environ[name])
    default = Path.home() / "Android" / "Sdk"
    return default if default.exists() else None


def find_tool(name: str) -> str | None:
    from_path = shutil.which(name)
    if from_path:
        return from_path
    sdk = android_sdk_root()
    if not sdk:
        return None
    build_tools = sdk / "build-tools"
    if not build_tools.exists():
        return None
    candidates = sorted(build_tools.glob(f"*/{name}"))
    return str(candidates[-1]) if candidates else None


def run(cmd: list[str]) -> bool:
    result = subprocess.run(cmd, text=True, capture_output=True)
    if result.returncode != 0:
        print(result.stdout, end="")
        print(result.stderr, end="", file=sys.stderr)
        return False
    return True


def is_signature_entry(name: str) -> bool:
    upper = name.upper()
    return upper.startswith("META-INF/") and upper.endswith(SIGNATURE_SUFFIXES)


def source_abis(apk: Path) -> list[str]:
    with zipfile.ZipFile(apk) as archive:
        names = archive.namelist()
    return [abi for abi in SUPPORTED_ABIS if any(name.startswith(f"lib/{abi}/") for name in names)]


def resolve_abi_libs(path: Path, library_name: str, abis: list[str]) -> dict[str, Path]:
    """Resolve a per-ABI library from a build output dir or one ABI-specific file."""
    path = path.resolve()
    resolved: dict[str, Path] = {}

    if path.is_dir():
        for abi in abis:
            candidate = path / abi / library_name
            if candidate.exists():
                resolved[abi] = candidate
    elif path.is_file():
        parent_abi = path.parent.name
        if parent_abi in abis:
            resolved[parent_abi] = path
            sibling_root = path.parent.parent
            for abi in abis:
                candidate = sibling_root / abi / library_name
                if candidate.exists():
                    resolved[abi] = candidate
        elif len(abis) == 1:
            resolved[abis[0]] = path

    missing = sorted(set(abis) - set(resolved))
    if missing:
        raise FileNotFoundError(
            f"Could not resolve {library_name} for ABI(s): {', '.join(missing)} from {path}"
        )
    return resolved


def compile_java_helper(java_src: Path, gvr_aar: Path, temp_dir: Path) -> Path | None:
    """Compile the optional helper into a standalone classesN.dex payload."""
    javac = shutil.which("javac")
    d8 = find_tool("d8")
    if not javac or not d8:
        print("WARNING: javac or d8 unavailable; skipping optional Java helper injection.")
        return None
    if not gvr_aar.exists():
        print(f"WARNING: GVR AAR not found: {gvr_aar}; skipping Java helper injection.")
        return None

    classes_dir = temp_dir / "helper_classes"
    dex_dir = temp_dir / "helper_dex"
    classes_dir.mkdir()
    dex_dir.mkdir()
    with zipfile.ZipFile(gvr_aar) as archive:
        archive.extract("classes.jar", temp_dir)

    sdk = android_sdk_root()
    android_jar = sdk / "platforms/android-26/android.jar" if sdk else None
    if not android_jar or not android_jar.exists():
        print("WARNING: Android API 26 android.jar unavailable; skipping Java helper injection.")
        return None

    java_files = [str(path) for path in java_src.rglob("*.java")]
    if not java_files:
        print(f"WARNING: no Java files found under {java_src}; skipping helper injection.")
        return None
    classpath = os.pathsep.join((str(temp_dir / "classes.jar"), str(android_jar)))
    if not run([javac, "-source", "8", "-target", "8", "-cp", classpath,
                "-d", str(classes_dir), *java_files]):
        print("WARNING: Java helper compilation failed; continuing without helper DEX.")
        return None
    compiled_classes = [str(path) for path in classes_dir.rglob("*.class")]
    if not run([d8, "--min-api", "21", "--lib", str(android_jar), "--output", str(dex_dir),
                *compiled_classes, str(temp_dir / "classes.jar")]):
        print("WARNING: Java helper DEX conversion failed; continuing without helper DEX.")
        return None
    dex = dex_dir / "classes.dex"
    return dex if dex.exists() else None


def create_helper_jar(helper_dex: Path, temp_dir: Path) -> Path:
    helper_jar = temp_dir / "gvrshim-helper.jar"
    with zipfile.ZipFile(helper_jar, "w") as archive:
        archive.write(helper_dex, "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
    return helper_jar


def next_dex_name(existing_names: set[str]) -> str:
    index = 2
    while f"classes{index}.dex" in existing_names:
        index += 1
    return f"classes{index}.dex"


def dex_index(name: str) -> int | None:
    if name == "classes.dex":
        return 1
    if name.startswith("classes") and name.endswith(".dex"):
        value = name[len("classes"):-len(".dex")]
        if value.isdigit() and int(value) >= 2:
            return int(value)
    return None


def shifted_dex_name(name: str) -> str:
    index = dex_index(name)
    if index is None:
        return name
    return "classes2.dex" if index == 1 else f"classes{index + 1}.dex"


def suggest_vr_activities(package: str) -> list[str]:
    return KNOWN_VR_ACTIVITIES.get(package, [])


def add_daydream_vr_mode(input_apk: Path, temp_dir: Path, activities: list[str]) -> Path:
    """Add the Android N+ static VR-listener declaration to selected activities."""
    apktool = shutil.which("apktool")
    if not apktool:
        raise FileNotFoundError("apktool is required when --vr-activity is used")

    decoded = temp_dir / "decoded"
    rebuilt = temp_dir / "manifest-vr-mode.apk"
    if not run([apktool, "d", "-f", "-s", str(input_apk), "-o", str(decoded)]):
        raise RuntimeError("apktool failed to decode the APK for VR-mode manifest patching")

    manifest = decoded / "AndroidManifest.xml"
    tree = ET.parse(manifest)
    root = tree.getroot()
    name_attr = f"{{{ANDROID_NS}}}name"
    vr_mode_attr = f"{{{ANDROID_NS}}}enableVrMode"
    package = root.get("package", "")
    selected = {
        f"{package}{name}" if name.startswith(".")
        else f"{package}.{name}" if "." not in name
        else name
        for name in activities
    }
    matched: list[str] = []
    for activity in root.findall("./application/activity"):
        name = activity.get(name_attr)
        if name in selected:
            activity.set(vr_mode_attr, DAYDREAM_VR_LISTENER)
            matched.append(name)
    missing = sorted(selected - set(matched))
    if missing:
        raise ValueError(f"VR-mode activity not found in manifest: {', '.join(missing)}")

    ET.register_namespace("android", ANDROID_NS)
    tree.write(manifest, encoding="utf-8", xml_declaration=True)
    if not run([apktool, "b", str(decoded), "-o", str(rebuilt)]):
        raise RuntimeError("apktool failed to rebuild the VR-mode manifest APK")
    print(f"Enabled static Daydream VR mode for: {', '.join(matched)}")
    return rebuilt


def zipalign(apk: Path) -> bool:
    tool = find_tool("zipalign")
    if not tool:
        print("WARNING: zipalign not found; APK remains unaligned.")
        return False
    aligned = apk.with_suffix(".aligned.apk")
    if not run([tool, "-f", "-p", "4", str(apk), str(aligned)]):
        print("WARNING: zipalign failed; retaining unaligned APK.")
        return False
    aligned.replace(apk)
    return True


def ensure_debug_keystore(path: Path) -> bool:
    if path.exists():
        return True
    keytool = shutil.which("keytool")
    if not keytool:
        print("ERROR: keytool not found; cannot generate debug keystore.")
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    return run([
        keytool, "-genkeypair", "-keystore", str(path), "-alias", "androiddebugkey",
        "-storepass", "android", "-keypass", "android", "-keyalg", "RSA",
        "-keysize", "2048", "-validity", "10000",
        "-dname", "CN=Android Debug,O=Android,C=US",
    ])


def sign_apk(apk: Path, keystore: Path | None) -> bool:
    tool = find_tool("apksigner")
    if not tool:
        print("ERROR: apksigner not found; APK must be signed manually.")
        return False
    keystore = keystore or apk.parent / "debug.keystore"
    if not ensure_debug_keystore(keystore):
        return False
    signed = apk.with_suffix(".signed.apk")
    if not run([
        tool, "sign", "--ks", str(keystore), "--ks-key-alias", "androiddebugkey",
        "--ks-pass", "pass:android", "--key-pass", "pass:android",
        "--out", str(signed), str(apk),
    ]):
        return False
    signed.replace(apk)
    return run([tool, "verify", "--verbose", str(apk)])


def patch_apk(args: argparse.Namespace) -> bool:
    input_apk = args.input_apk.resolve()
    output_apk = args.output_apk.resolve()
    shim_root = args.shim_libs.resolve()
    gvr_root = args.gvr_libs.resolve()

    if not input_apk.exists():
        print(f"ERROR: input APK not found: {input_apk}")
        return False
    if input_apk == output_apk:
        print("ERROR: output APK must differ from the input APK.")
        return False

    output_apk.parent.mkdir(parents=True, exist_ok=True)
    helper_dex: Path | None = None
    with tempfile.TemporaryDirectory() as tmp:
        tmpdir = Path(tmp)
        source_apk = input_apk
        if args.vr_activity:
            try:
                source_apk = add_daydream_vr_mode(input_apk, tmpdir, args.vr_activity)
            except (FileNotFoundError, RuntimeError, ValueError) as error:
                print(f"ERROR: {error}")
                return False

        abis = source_abis(source_apk)
        for abi in args.add_abi:
            if abi not in abis:
                abis.append(abi)
        if not abis:
            print("ERROR: input APK has no supported native ABI. Use --add-abi if intentional.")
            return False

        try:
            shim_libs = resolve_abi_libs(shim_root, "libvrapi.so", abis)
            gvr_libs = resolve_abi_libs(gvr_root, "libgvx.so", abis)
            bridge_libs = resolve_abi_libs(shim_root, "libgvrshimbridge.so", abis)
        except FileNotFoundError as error:
            print(f"ERROR: {error}")
            return False

        if args.java_src:
            helper_dex = compile_java_helper(args.java_src.resolve(), args.gvr_aar.resolve(), tmpdir)
        helper_jar = create_helper_jar(helper_dex, tmpdir) if helper_dex else None

        with zipfile.ZipFile(source_apk, "r") as source:
            existing_names = set(source.namelist())
            with zipfile.ZipFile(output_apk, "w") as target:
                if helper_dex and args.prepend_java_helper:
                    target.write(helper_dex, "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
                    print("Injected optional Java helper as classes.dex")
                for item in source.infolist():
                    original_filename = item.filename
                    if is_signature_entry(original_filename):
                        continue
                    if any(original_filename in (
                               f"lib/{abi}/libvrapi.so",
                               f"lib/{abi}/libgvx.so",
                               f"lib/{abi}/libgvrshimbridge.so",
                           )
                           for abi in abis):
                        continue
                    if helper_dex and args.prepend_java_helper:
                        shifted = shifted_dex_name(original_filename)
                        if shifted != original_filename:
                            item = zipfile.ZipInfo(shifted, date_time=item.date_time)
                            item.compress_type = zipfile.ZIP_DEFLATED
                            item.external_attr = source.getinfo(original_filename).external_attr
                    target.writestr(item, source.read(original_filename))

                for abi in abis:
                    target.write(shim_libs[abi], f"lib/{abi}/libvrapi.so",
                                 compress_type=zipfile.ZIP_STORED)
                    target.write(gvr_libs[abi], f"lib/{abi}/libgvx.so",
                                 compress_type=zipfile.ZIP_STORED)
                    target.write(bridge_libs[abi], f"lib/{abi}/libgvrshimbridge.so",
                                 compress_type=zipfile.ZIP_STORED)
                    print(f"Injected {abi}: libvrapi.so + private libgvx.so + "
                          "libgvrshimbridge.so")

                if helper_dex and not args.prepend_java_helper:
                    dex_name = next_dex_name(existing_names)
                    target.write(helper_dex, dex_name, compress_type=zipfile.ZIP_DEFLATED)
                    print(f"Injected optional Java helper as {dex_name}")
                if helper_jar and args.isolated_java_helper:
                    target.write(helper_jar, "assets/gvrshim/helper.jar",
                                 compress_type=zipfile.ZIP_DEFLATED)
                    print("Injected isolated Java helper jar asset")

    zipalign(output_apk)
    if args.sign and not sign_apk(output_apk, args.keystore.resolve() if args.keystore else None):
        return False
    print(f"Patched APK: {output_apk}")
    if not args.sign:
        print("APK is unsigned. Re-run with --sign or sign it before installation.")

    # Helpful guidance for system shells
    try:
        with zipfile.ZipFile(input_apk) as z:
            raw_manifest = z.read("AndroidManifest.xml")
        # Best-effort package extraction without full AXML parse
        pkg_hint = ""
        for candidate in KNOWN_VR_ACTIVITIES:
            if candidate.encode() in raw_manifest:
                pkg_hint = candidate
                break
        if pkg_hint:
            suggestions = suggest_vr_activities(pkg_hint)
            if suggestions and not args.vr_activity:
                print("\nNOTE: This looks like a system shell APK.")
                print(f"      Consider re-patching with:  --vr-activity {' '.join(suggestions)}")
                print("      (or the exact activity names from its manifest) so it lands on the headset panel")
                print("      instead of the 2D compatibility display.")
    except Exception:
        pass

    return True


def main() -> int:
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input_apk", type=Path)
    parser.add_argument("output_apk", type=Path)
    parser.add_argument("--shim-libs", type=Path, default=repo / "poc/shim/libs",
                        help="Directory containing <abi>/libvrapi.so build outputs.")
    parser.add_argument("--gvr-libs", type=Path, default=repo / "poc/shim/libs",
                        help="Directory containing private <abi>/libgvx.so.")
    parser.add_argument("--add-abi", action="append", choices=SUPPORTED_ABIS, default=[],
                        help="Inject an ABI absent from the original APK. Repeatable.")
    parser.add_argument("--java-src", type=Path,
                        help="Optional GvrContextProvider source dir. Recommended on Mirage "
                             "Solo because Java-owned GvrLayout bootstrap is the safe default.")
    parser.add_argument("--prepend-java-helper", action="store_true",
                        help="Inject the helper/GVR SDK dex as classes.dex and shift existing "
                             "classes*.dex files. Use this when an APK bundles older GVR Java "
                             "classes that would otherwise shadow the helper's SDK classes.")
    parser.add_argument("--isolated-java-helper", action="store_true",
                        help="Also package the helper/GVR SDK dex as an asset jar for an "
                             "isolated DexClassLoader. This avoids replacing an app's own "
                             "bundled GVR Java classes.")
    parser.add_argument("--vr-activity", action="append", default=[],
                        help="Activity name to mark with Android N+ static Daydream VR mode. "
                             "Repeatable; use the exact manifest name such as "
                             "'.activity.DialogVrActivity'.")
    parser.add_argument("--gvr-aar", type=Path,
                        default=repo / "gvr-android-sdk/libraries/sdk-base-1.200.0.aar")
    parser.add_argument("--sign", action="store_true",
                        help="Sign with the supplied keystore or a generated debug keystore.")
    parser.add_argument("--keystore", type=Path)
    return 0 if patch_apk(parser.parse_args()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
