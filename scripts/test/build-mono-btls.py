"""Build Mono 6.12 BTLS with the native lookup and trust ownership fixes."""
import argparse
import hashlib
import os
from pathlib import Path
import platform
import shutil
import subprocess
import tarfile
import urllib.request

MONO_TAG = "mono-6.12.0.206"
BORINGSSL_COMMIT = "296137cf989688b03ed89f72cd7bfd86d470441e"
ARCHIVES = {
    "mono.tar.gz": (f"https://codeload.github.com/mono/mono/tar.gz/refs/tags/{MONO_TAG}",
                    "52ca15df4e29d08fbeb7a85bb35db1b2313521999473c5960e50d9bd56389c2e"),
    "boringssl.tar.gz": (f"https://codeload.github.com/mono/boringssl/tar.gz/{BORINGSSL_COMMIT}",
                        "4063858d9fa125d0eaee0ff535311861c744a9dccb98da4d80c21f0bcf48005d"),
}


def archive(cache, name):
    url, expected = ARCHIVES[name]
    path = cache / name
    if not path.exists():
        with urllib.request.urlopen(url, timeout=90) as response, path.with_suffix(".download").open("wb") as output:
            shutil.copyfileobj(response, output)
        path.with_suffix(".download").replace(path)
    with path.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != expected:
            raise RuntimeError(f"SHA-256 mismatch for {path}")
    return tarfile.open(path, mode="r:gz")


def replace(path, old, new):
    content = path.read_text(encoding="utf-8")
    if content.count(old) != 1:
        raise RuntimeError(f"Unexpected upstream source in {path}")
    path.write_text(content.replace(old, new), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--archives", type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    cache = (args.archives or output / "archives").resolve()
    cache.mkdir(parents=True, exist_ok=True)
    source = output / "source"
    mono = f"mono-{MONO_TAG}"
    btls = source / mono / "mono/btls"
    boring = source / f"boringssl-{BORINGSSL_COMMIT}"
    with archive(cache, "mono.tar.gz") as compressed:
        members = [file for file in compressed.getmembers()
                   if file.name.startswith(f"{mono}/mono/btls/") or file.name == f"{mono}/mono/utils/mono-errno.h"]
        compressed.extractall(source, members=members, filter="data")
    with archive(cache, "boringssl.tar.gz") as compressed:
        compressed.extractall(source, filter="data")

    # X509_add1_* stores a duplicate. Release the caller's temporary
    # object on both success and error.
    x509 = btls / "btls-x509.c"
    for action, name in (("trust", "trust"), ("reject", "reject")):
        replace(x509, f"\treturn X509_add1_{action}_object (x509, {name});",
                f"\tint ret = X509_add1_{action}_object (x509, {name});\n"
                f"\tASN1_OBJECT_free ({name});\n\treturn ret;")

    # The lookup owns its nodes even when a registration is removed
    # before the store is destroyed.
    replace(btls / "btls-x509-lookup-mono.c",
            "\t\t\t*ptr = (*ptr)->next;\n\t\t\treturn 1;",
            "\t\t\tMonoLookupNode *node = *ptr;\n"
            "\t\t\t*ptr = node->next;\n\t\t\tOPENSSL_free (node);\n\t\t\treturn 1;")

    architecture = {"AMD64": "x86_64", "ARM64": "aarch64"}.get(platform.machine(), platform.machine())
    build = output / "build"
    configure = ["cmake", "-S", str(btls), "-B", str(build), "-DCMAKE_BUILD_TYPE=Release",
                 f"-DBTLS_ARCH={architecture}", f"-DBTLS_ROOT={boring}", "-DOPENSSL_NO_ASM=ON"]
    env = os.environ.copy()
    if os.name == "nt":
        configure += ["-A", "x64" if architecture == "x86_64" else "ARM64"]
        env["CL"] = f"{env.get('CL', '')} /utf-8"
        env["_CL_"] = f"{env.get('_CL_', '')} /WX-"
    subprocess.run(configure, env=env, check=True)
    subprocess.run(["cmake", "--build", str(build), "--config", "Release",
                    "--parallel", "4", "--target", "mono-btls-shared"], env=env, check=True)
    stem = "libmono-btls-shared"
    if os.name == "nt":
        library = build / "Release" / (stem + ".dll")
    elif platform.system() == "Darwin":
        library = build / (stem + ".dylib")
    else:
        library = build / (stem + ".so")
    shutil.copy2(library, output / library.name)
    print(output / library.name)


if __name__ == "__main__":
    main()
