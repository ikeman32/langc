import json
import zipfile
from pathlib import Path

root = Path(__file__).resolve().parent
pkg = json.loads((root / "package.json").read_text(encoding="utf-8"))

name = pkg["name"]
version = pkg["version"]
publisher = pkg["publisher"]
display_name = pkg["displayName"]
description = pkg["description"]
engine = pkg["engines"]["vscode"]

manifest = f"""<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="{name}" Version="{version}" Publisher="{publisher}" />
    <DisplayName>{display_name}</DisplayName>
    <Description xml:space="preserve">{description}</Description>
    <Categories>Programming Languages</Categories>
    <Properties>
      <Property Id="Microsoft.VisualStudio.Code.Engine" Value="{engine}" />
    </Properties>
  </Metadata>
  <Installation>
    <InstallationTarget Id="Microsoft.VisualStudio.Code" />
  </Installation>
  <Dependencies />
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true" />
  </Assets>
</PackageManifest>"""

content_types = """<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
  <Default Extension=".json" ContentType="application/json" />
  <Default Extension=".vsixmanifest" ContentType="text/xml" />
</Types>"""

out_vsix = root / f"{name}-{version}.vsix"
with zipfile.ZipFile(out_vsix, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("extension.vsixmanifest", manifest)
    z.writestr("[Content_Types].xml", content_types)
    z.write(root / "package.json", "extension/package.json")
    z.write(root / "language-configuration.json", "extension/language-configuration.json")
    z.write(root / "syntaxes" / "langc.tmLanguage.json", "extension/syntaxes/langc.tmLanguage.json")
    z.write(root / "snippets" / "langc.json", "extension/snippets/langc.json")

print(f"Built {out_vsix}")