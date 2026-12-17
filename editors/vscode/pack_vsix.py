#!/usr/bin/env python3
"""Zero-dependency Open Packaging Conventions (.vsix) packager for editors/vscode."""

import json
import os
from pathlib import Path
import xml.sax.saxutils as saxutils
import zipfile

EXT_DIR = Path(__file__).resolve().parent
PKG_PATH = EXT_DIR / "package.json"

CONTENT_TYPES_XML = """<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json"/>
  <Default Extension=".js" ContentType="application/javascript"/>
  <Default Extension=".md" ContentType="text/markdown"/>
  <Default Extension=".vsixmanifest" ContentType="text/xml"/>
</Types>
"""


def build_manifest(pkg: dict) -> str:
    publisher = saxutils.escape(pkg.get("publisher", "pseudocode-interpreter"))
    name = saxutils.escape(pkg["name"])
    version = saxutils.escape(pkg["version"])
    display_name = saxutils.escape(pkg.get("displayName", name))
    description = saxutils.escape(pkg.get("description", ""))
    engine = saxutils.escape(pkg.get("engines", {}).get("vscode", "^1.85.0"))
    categories = saxutils.escape(",".join(pkg.get("categories", ["Programming Languages"])))

    return f"""<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011" xmlns:d="http://schemas.microsoft.com/developer/vsx-schema-design/2011">
  <Metadata>
    <Identity Language="en-US" Id="{name}" Version="{version}" Publisher="{publisher}"/>
    <DisplayName>{display_name}</DisplayName>
    <Description xml:space="preserve">{description}</Description>
    <Categories>{categories}</Categories>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code"/>
  </Installation>
  <Dependencies/>
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Content.Details" Path="extension/README.md" Addressable="true"/>
  </Assets>
  <Properties>
    <Property Id="Microsoft.VisualStudio.Code.Engine" Value="{engine}"/>
  </Properties>
</PackageManifest>
"""


def main() -> None:
    with PKG_PATH.open("r", encoding="utf-8") as f:
        pkg = json.load(f)

    out_name = f"{pkg['name']}-{pkg['version']}.vsix"
    out_path = EXT_DIR / out_name

    include_files = [
        "package.json",
        "extension.js",
        "language-configuration.json",
        "README.md",
        "syntaxes/pseudocode.tmLanguage.json",
        "snippets/pseudocode.json",
    ]

    with zipfile.ZipFile(out_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("[Content_Types].xml", CONTENT_TYPES_XML)
        zf.writestr("extension.vsixmanifest", build_manifest(pkg))
        for rel in include_files:
            src = EXT_DIR / rel
            if not src.is_file():
                raise FileNotFoundError(f"Missing required extension file: {src}")
            zf.write(src, arcname=f"extension/{rel}")

    size_kb = os.path.getsize(out_path) / 1024.0
    print(f"Packaged VSIX: {out_path} ({size_kb:.1f} KiB)")


if __name__ == "__main__":
    main()
