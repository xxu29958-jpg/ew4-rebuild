"""Create a stable unsigned APK without changing payloads or compression types."""
from pathlib import Path
import zipfile

APK_ENTRY_TIME = (1980, 1, 1, 0, 0, 0)


def native_inputs(repo):
    """Files hashed by the Android receipt, including directly compiled model data."""
    files = [repo / "CMakeLists.txt", *sorted((repo / "cmake").glob("*.cmake"))]
    for tree in ("android", "src"):
        for extension in ("cpp", "hpp", "inl"):
            files.extend(sorted((repo / tree).rglob("*." + extension)))
    return files


def assemble_apk(resource_apk, destination, additions):
    """Merge AAPT output with compiled files; reject ambiguous duplicate names."""
    destination = Path(destination)
    if destination.exists():
        raise FileExistsError(destination)
    with zipfile.ZipFile(resource_apk) as source:
        entries = {}
        for entry in source.infolist():
            if entry.filename in entries:
                raise ValueError("Duplicate APK entry: " + entry.filename)
            entries[entry.filename] = (entry, None)
        for path, name in additions:
            if name in entries:
                raise ValueError("Duplicate APK entry: " + name)
            entries[name] = (None, Path(path))
        with zipfile.ZipFile(destination, "x") as output:
            for name in sorted(entries):
                original, path = entries[name]
                entry = zipfile.ZipInfo(name, APK_ENTRY_TIME)
                entry.create_system = 3
                entry.external_attr = (0o40755 if name.endswith("/") else 0o100644) << 16
                if name.endswith("/"):
                    entry.external_attr |= 0x10
                # Stored WAV/MP3 entries must stay stored for AssetFileDescriptor, and .so libraries stay stored for 16-KiB page alignment.
                entry.compress_type = (
                    original.compress_type
                    if original
                    else (zipfile.ZIP_STORED if name.endswith(".so") else zipfile.ZIP_DEFLATED)
                )
                data = source.read(original) if original else path.read_bytes()
                output.writestr(entry, data, compresslevel=9)
