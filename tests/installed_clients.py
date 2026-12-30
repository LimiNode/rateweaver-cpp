"""Build the same two-TU application against independently relocated SDKs."""

import argparse
import json
import pathlib
import re
import shutil
import subprocess
import tempfile

Path = pathlib.Path
tests = Path(__file__).resolve().parent


def run(*args):
    print("+", *args, flush=True)
    subprocess.run(args, check=True)


def check_dependencies(build, expected):
    for unit in ("main", "peer"):
        # Visual Studio emits /sourceDependencies JSON. Makefile generators
        # retain the compiler depfile, including headers from SYSTEM roots.
        manifest = build / (unit + ".json")
        if manifest.exists():
            includes = json.loads(manifest.read_text(encoding="utf-8-sig"))["Data"]["Includes"]
        else:
            files = list(build.rglob(unit + ".cpp.o*.d"))
            if len(files) != 1:
                raise RuntimeError(f"Missing compiler dependencies for {unit}: {files}")
            raw = files[0].read_text(encoding="utf-8")
            includes = [path.replace("\\ ", " ") for path in re.split(r"(?<!\\)\s+", raw)]
        headers = set()
        for path in map(Path, includes):
            if path.name == "kurlyk.hpp" or any(
                parent.name == "kurlyk" and parent.parent.name in ("include", "rateweaver-kurlyk-http")
                for parent in path.parents
            ):
                headers.add(path.resolve())
        required = {expected / "kurlyk.hpp", expected / "kurlyk/http/HttpClient.hpp",
                    expected / "kurlyk/http/HttpRequestManager.hpp"}
        if not required.issubset(headers) or any(expected not in h.parents for h in headers):
            raise RuntimeError(f"Expected Kurlyk under {expected}, found {headers}")
        print(f"{unit}.cpp: {len(headers)} Kurlyk headers from {expected}", flush=True)


def compare_headers(source, target):
    for src in source.rglob("*.hpp"):
        if src.read_bytes() != (target / src.relative_to(source)).read_bytes():
            raise RuntimeError(f"Installed header mismatch for {src}")


def exercise(args, root):
    def install(build, prefix):
        run("cmake", "--install", build, "--config", args.config, "--prefix", prefix)

    def configure(build, *flags, prefixes):
        run("cmake", "-S", tests / "full_kurlyk", "-B", build, "-G", args.generator,
            *(["-A", args.platform] if args.platform else []),
            f"-DCMAKE_CXX_COMPILER={args.compiler}", f"-DCMAKE_BUILD_TYPE={args.config}",
            f"-DTEST_OPENSSL_ROOT={args.ssl}", "-DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF",
            "-DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF",
            "-DCMAKE_PREFIX_PATH=" + ";".join([str(p) for p in prefixes] + [args.prefixes]), *flags)

    def consumer(name, client, sdk, full=None):
        build = root / name
        if client == "http":
            includes = sdk / "include/rateweaver-kurlyk-http"
        else:
            includes = full / "include"
        configure(build, f"-DINSTALLED_CLIENT={client}",
                  f"-DKURLYK_ASIO_INCLUDE_DIR={asio}", prefixes=[sdk, full] if full else [sdk])
        run("cmake", "--build", build, "--config", args.config)
        check_dependencies(build, includes)
        run("ctest", "--test-dir", build, "-C", args.config, "--output-on-failure")

    stage = root / "stage"
    sdk = root / "sdk"
    install(args.build, stage)
    stage.rename(sdk)
    if (sdk / "include/kurlyk.hpp").exists() or (sdk / "include/kurlyk").exists():
        raise RuntimeError("The HTTP package installed Kurlyk into the shared include directory")
    pinned = tests.parent / "external/kurlyk"
    http = sdk / "include/rateweaver-kurlyk-http"
    compare_headers(pinned / "include", http)
    # Asio is an independent header dependency of full Kurlyk.
    asio = root / "asio"
    shutil.copytree(pinned / "external/asio/include", asio)
    consumer("http", "http", sdk)
    versions = [("1.2.1", pinned)]
    if args.legacy:
        versions.append(("1.2.0", args.legacy))
    upstream = {}
    for version, source in versions:
        build = root / ("upstream-" + version)
        configure(build, "-DSTAGE_ONLY=ON", f"-DKURLYK_SOURCE_DIR={source}", prefixes=[sdk])
        install(build, stage)
        full = root / ("full-" + version)
        stage.rename(full)
        upstream[version] = (build, full)
        consumer("use-" + version, version, sdk, full)
        for header in ("HttpClient.hpp", "HttpRequestManager.hpp"):
            path = Path("include/kurlyk/http") / header
            if (source / path).read_bytes() != (full / path).read_bytes():
                raise RuntimeError(f"Wrong full client header for {path}")

    # Prefer different upstream and bundled versions for collision checks.
    version = "1.2.0" if args.legacy else "1.2.1"
    build, full = upstream[version]
    # Reverse the order of the separate installs and relocate both again.
    install(build, stage)
    reverse_full = root / "reverse-full"
    stage.rename(reverse_full)
    install(args.build, stage)
    reverse_sdk = root / "reverse-sdk"
    stage.rename(reverse_sdk)
    compare_headers(full / "include", reverse_full / "include")
    compare_headers(sdk / "include", reverse_sdk / "include")
    if args.legacy:
        consumer("use-reverse", version, reverse_sdk, reverse_full)

    # Check each installation order using fresh prefixes. The full client's
    # generated bridge and its whole header tree must survive unchanged.
    for index, order in enumerate(((build, args.build), (args.build, build))):
        for tree in order:
            install(tree, stage)
        shared = root / f"shared-{index}"
        stage.rename(shared)
        compare_headers(full / "include", shared / "include")
        compare_headers(sdk / "include", shared / "include")
        # A separate build directory per selection prevents CMake cache reuse.
        if index == 0 or args.legacy:
            consumer(f"shared-full-{index}", version, shared, shared)
        if index == 1 or args.legacy:
            consumer(f"shared-http-{index}", "http", shared)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("build", "config", "generator", "compiler", "platform", "ssl", "legacy", "prefixes"):
        parser.add_argument("--" + arg, required=True)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="sdk-", dir=options.build) as work:
        exercise(options, Path(work).resolve())
