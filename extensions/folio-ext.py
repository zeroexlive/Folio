#!/usr/bin/env python3
"""Optional VSIX manager; no runtime starts unless explicitly requested."""

import argparse
import ctypes
import errno
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import tempfile
import urllib.parse
import urllib.request
import zipfile

BASE = (
    pathlib.Path(os.environ.get("XDG_DATA_HOME", pathlib.Path.home() / ".local/share"))
    / "folio"
    / "extensions"
)
LIMIT = 128 * 1024 * 1024
JSON_LIMIT = 2 * 1024 * 1024
MANIFEST_LIMIT = 1024 * 1024
MAX_ENTRIES = 20000
ALLOWED_HOST = "open-vsx.org"


def ident(value):
    if not isinstance(value, str) or not re.fullmatch(
        r"[A-Za-z0-9_-]+\.[A-Za-z0-9_.-]+", value
    ) or ".." in value:
        raise ValueError("invalid extension ID")
    return value.lower()


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def entry(root, rel):
    path = (root / rel).resolve()
    if not path.is_relative_to(root.resolve()) or not path.is_file():
        raise ValueError("invalid extension path")
    return path


def validate_open_vsx_url(url):
    parsed = urllib.parse.urlparse(url)
    if (
        parsed.scheme != "https"
        or parsed.hostname != ALLOWED_HOST
        or parsed.username is not None
        or parsed.password is not None
        or parsed.port not in (None, 443)
    ):
        raise ValueError("unexpected download host; download VSIX manually")
    return url


class ValidatingRedirectHandler(urllib.request.HTTPRedirectHandler):
    max_redirections = 5

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        validate_open_vsx_url(newurl)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def open_validated(url, timeout):
    validate_open_vsx_url(url)
    opener = urllib.request.build_opener(ValidatingRedirectHandler())
    response = opener.open(url, timeout=timeout)
    validate_open_vsx_url(response.geturl())
    return response


def read_json_url(url, timeout=20):
    with open_validated(url, timeout) as response:
        data = response.read(JSON_LIMIT + 1)
    if len(data) > JSON_LIMIT:
        raise ValueError("Open VSX response too large")
    return json.loads(data)


def rename_no_replace(source, destination):
    """Atomically publish source only if destination does not exist."""
    syscall_numbers = {
        "x86_64": 316,
        "AMD64": 316,
        "i386": 353,
        "i686": 353,
        "armv7l": 382,
        "armv6l": 382,
        "aarch64": 276,
        "arm64": 276,
        "riscv64": 276,
    }
    number = syscall_numbers.get(platform.machine())
    if number is not None:
        libc = ctypes.CDLL(None, use_errno=True)
        result = libc.syscall(
            number,
            -100,  # AT_FDCWD
            os.fsencode(source),
            -100,
            os.fsencode(destination),
            1,  # RENAME_NOREPLACE
        )
        if result == 0:
            return
        error = ctypes.get_errno()
        if error == errno.EEXIST:
            raise ValueError("already installed; remove first")
        if error not in (errno.ENOSYS, errno.EINVAL):
            raise OSError(error, os.strerror(error), str(destination))

    # Portable fallback: claim the destination first, then move children.
    # This cannot replace an existing extension, though publication is not
    # atomic on platforms without renameat2.
    try:
        destination.mkdir()
    except FileExistsError:
        raise ValueError("already installed; remove first") from None
    try:
        for child in source.iterdir():
            child.rename(destination / child.name)
        source.rmdir()
    except BaseException:
        shutil.rmtree(destination, ignore_errors=True)
        raise


def install(file):
    BASE.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.TemporaryDirectory(dir=BASE) as td, zipfile.ZipFile(file) as archive:
        staging = pathlib.Path(td) / "extension"
        staging.mkdir()
        total = 0
        seen = set()
        entries = archive.infolist()
        if len(entries) > MAX_ENTRIES:
            raise ValueError("VSIX exceeds extraction budget")

        for info in entries:
            if not info.filename.startswith("extension/"):
                continue
            rel = pathlib.PurePosixPath(info.filename[len("extension/"):])
            if not rel.parts:
                continue
            mode_type = (info.external_attr >> 16) & 0o170000
            if (
                rel.is_absolute()
                or any(part in ("", ".", "..") for part in rel.parts)
                or "\\" in str(rel)
                or "\x00" in str(rel)
                or info.flag_bits & 0x1
                or mode_type not in (0, 0o040000, 0o100000)
            ):
                raise ValueError("unsafe VSIX entry")
            destination = staging.joinpath(*rel.parts)
            if destination in seen:
                raise ValueError("duplicate entry")
            seen.add(destination)

            if info.is_dir():
                destination.mkdir(parents=True, exist_ok=True)
                continue
            if destination.exists() or destination.is_symlink():
                raise ValueError("duplicate entry")
            destination.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(info) as source, destination.open("xb") as output:
                while True:
                    chunk = source.read(65536)
                    if not chunk:
                        break
                    total += len(chunk)
                    if total > LIMIT:
                        raise ValueError("VSIX exceeds extraction budget")
                    output.write(chunk)

        manifest_path = staging / "package.json"
        if not manifest_path.is_file() or manifest_path.stat().st_size > MANIFEST_LIMIT:
            raise ValueError("invalid extension manifest")
        manifest = read(manifest_path)
        if not isinstance(manifest, dict):
            raise ValueError("invalid extension manifest")
        extension_id = ident(manifest["publisher"] + "." + manifest["name"])
        rename_no_replace(staging, BASE / extension_id)
        print("Installed", extension_id, "(not executed)")


def theme(extension_id, index, out):
    root = BASE / ident(extension_id)
    manifest = read(root / "package.json")
    theme_entry = manifest["contributes"]["themes"][index]
    value = read(entry(root, theme_entry["path"]))
    typ = "light" if theme_entry.get("uiTheme") == "vs" else "dark"
    colors = value.get("colors", {})
    mapped = {}
    mapping = {
        "editor.background": "editor.background",
        "editor.foreground": "editor.foreground",
        "sidebar.background": "sideBar.background",
        "activityBar.background": "activityBar.background",
        "statusBar.background": "statusBar.background",
        "panel.background": "panel.background",
        "text.secondary": "descriptionForeground",
        "border": "sideBar.border",
        "accent": "focusBorder",
        "sidebar.selection": "list.activeSelectionBackground",
        "hover": "list.hoverBackground",
    }
    for dest, source in mapping.items():
        color = colors.get(source, "")
        if isinstance(color, str) and re.fullmatch(r"#[0-9a-fA-F]{6}", color):
            mapped[dest] = color
    label = str(theme_entry.get("label", manifest["name"]))
    pathlib.Path(out).write_text(
        json.dumps(
            {
                "name": label.encode("utf-8")[:60].decode("utf-8", "ignore"),
                "type": typ,
                "colors": mapped,
            },
            indent=2,
        )
    )
    print("Import this JSON via View > Color themes:", out)


def search(query):
    if len(query) > 256:
        raise ValueError("search query too long")
    url = "https://open-vsx.org/api/-/search?" + urllib.parse.urlencode(
        {"query": query, "size": 15}
    )
    value = read_json_url(url)
    for extension in value.get("extensions", []):
        print(
            extension["namespace"] + "." + extension["name"],
            extension.get("version", ""),
            extension.get("displayName", ""),
        )


def download(extension_id):
    namespace, name = ident(extension_id).split(".", 1)
    metadata_url = (
        "https://open-vsx.org/api/"
        + urllib.parse.quote(namespace, safe="")
        + "/"
        + urllib.parse.quote(name, safe="")
        + "/latest"
    )
    metadata = read_json_url(metadata_url)
    url = validate_open_vsx_url(metadata["files"]["download"])

    BASE.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.NamedTemporaryFile(dir=BASE) as file, open_validated(
        url, timeout=30
    ) as response:
        total = 0
        while True:
            chunk = response.read(65536)
            if not chunk:
                break
            total += len(chunk)
            if total > LIMIT:
                raise ValueError("download too large")
            file.write(chunk)
        file.flush()
        install(file.name)


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="cmd", required=True)
    for command, argument in [
        ("install", "file"),
        ("search", "query"),
        ("download", "id"),
        ("remove", "id"),
        ("inspect", "id"),
    ]:
        sub.add_parser(command).add_argument(argument)
    sub.add_parser("list")
    theme_parser = sub.add_parser("theme")
    theme_parser.add_argument("id")
    theme_parser.add_argument("index", type=int)
    theme_parser.add_argument("output")
    run_parser = sub.add_parser("run")
    run_parser.add_argument("id")
    run_parser.add_argument("command")
    run_parser.add_argument("--trust", action="store_true")
    args = parser.parse_args()

    if args.cmd == "install":
        install(args.file)
    elif args.cmd == "search":
        search(args.query)
    elif args.cmd == "download":
        download(args.id)
    elif args.cmd == "remove":
        shutil.rmtree(BASE / ident(args.id))
    elif args.cmd == "inspect":
        directory = BASE / ident(args.id)
        manifest = read(directory / "package.json")
        print(directory.name, manifest.get("version", ""))
        print(manifest.get("description", ""))
        print(
            "Runtime:",
            "Node.js (partial API)" if manifest.get("main") else "Declarative",
        )
        contributes = manifest.get("contributes", {})
        print("Themes:", len(contributes.get("themes", [])))
        for command in contributes.get("commands", []):
            print("Command:", command.get("command", ""), command.get("title", ""))
    elif args.cmd == "theme":
        theme(args.id, args.index, args.output)
    elif args.cmd == "list":
        if not BASE.exists() or not any(BASE.iterdir()):
            print("No installed extensions. Search Open VSX or install a VSIX.")
        if BASE.exists():
            for directory in sorted(BASE.iterdir()):
                if directory.is_dir() and (directory / "package.json").is_file():
                    manifest = read(directory / "package.json")
                    print(
                        directory.name,
                        manifest.get("version", ""),
                        "JS" if manifest.get("main") else "declarative",
                    )
    elif args.cmd == "run":
        if not args.trust:
            raise ValueError(
                "Only run trusted extensions: explicit --trust required; "
                "code has your user privileges"
            )
        directory = BASE / ident(args.id)
        manifest = read(directory / "package.json")
        subprocess.run(
            [
                "node",
                str(pathlib.Path(__file__).with_name("ext_host.cjs")),
                str(entry(directory, manifest["main"])),
                args.command,
                str(directory),
            ],
            check=True,
        )


if __name__ == "__main__":
    try:
        main()
    except (
        OSError,
        ValueError,
        KeyError,
        IndexError,
        TypeError,
        zipfile.BadZipFile,
        subprocess.CalledProcessError,
    ) as error:
        raise SystemExit(str(error))
