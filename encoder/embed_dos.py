#!/usr/bin/env python3
"""Re-embed offline boot assets and the current HRMC.COM in the single HTML."""
from pathlib import Path
import base64
import html
import json
import re

web = Path(__file__).resolve().parent
root = web.parent
vendor = web / "vendor" / "dosformsx"
hrmc_license = (root / "LICENSE").read_text().strip() + "\n"
dos_credit = (
    "Pseudo DOS for MSX by Gaku (Tablacus)\n"
    "https://github.com/tablacus/dosformsx\n"
    "Thanks to Gaku and LSX-Dodgers, on which its command shell is based.\n"
    "https://github.com/tablacus/LSX-Dodgers\n\n"
    + (vendor / "LICENSE").read_text().strip()
    + "\n\nLSX-Dodgers license:\n"
    + (vendor / "LSX-LICENSE").read_text().strip()
    + "\n"
)

def b64(data):
    return base64.b64encode(data).decode("ascii")

dos_assets = {
    "boot": b64((vendor / "boot-sector.bin").read_bytes()),
    "command": b64((vendor / "COMMAND.COM").read_bytes()),
    "dos": b64((vendor / "DOS.SYS").read_bytes()),
    "dosLicense": b64(dos_credit.replace("\n", "\r\n").encode("ascii")),
}
hrmc_assets = {
    "viewer": b64((root / "viewer" / "HRMC.COM").read_bytes()),
    "hrmcLicense": b64(hrmc_license.replace("\n", "\r\n").encode("ascii")),
}
assert len((vendor / "boot-sector.bin").read_bytes()) == 512
path = web / "hrmc_encode.html"
s = path.read_text()
# Replace the readable MIT notice adjacent to the vendor-only data block.
assert "--" not in dos_credit
s, n = re.subn(r'(<!-- BEGIN THIRD-PARTY MIT ASSETS\n).*?(-->)',
               lambda m: m[1] + dos_credit + m[2], s, flags=re.S)
assert n == 1
# Keep the third-party and original payloads in separate JSON blocks.
for element_id, assets in (("dos-assets", dos_assets), ("hrmc-assets", hrmc_assets)):
    s, n = re.subn(r'(<script id="' + element_id + r'" type="application/json">).*?(</script>)',
                   lambda m: m[1] + "\n" + json.dumps(assets, indent=2) + "\n" + m[2],
                   s, flags=re.S)
    assert n == 1
for element_id, text in (("hrmcLicense", hrmc_license), ("dosLicense", dos_credit)):
    s, n = re.subn(r'(<pre id="' + element_id + r'">).*?(</pre>)',
                   lambda m: m[1] + html.escape(text) + m[2], s, flags=re.S)
    assert n == 1
path.write_text(s)
