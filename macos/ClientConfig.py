# SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
"""Share the existing project's OAuth application configuration at build time."""
import json
from pathlib import Path
import re
import sys

text = Path(sys.argv[1]).read_text().split('namespace PSNAuth {', 1)[1].split('}', 1)[0]
with Path(sys.argv[2]).open('w') as out:
    out.write('enum PSNClient {\n')
    for name in ('CLIENT_ID', 'CLIENT_SECRET', 'TOKEN_URL', 'REDIRECT_PAGE', 'LOGIN_URL'):
        value = re.search(r'\b' + name + r'\s*=\s*(?:QString\(\s*)?"([^"]+)"', text)[1]
        out.write('    static let ' + name + ' = ' + json.dumps(value) + '\n')
    out.write('}\n')
