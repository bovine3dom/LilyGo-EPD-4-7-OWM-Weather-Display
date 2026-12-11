# SPDX-License-Identifier: GPL-3.0-only
Import('env')
import shutil
# PlatformIO selects cross compilers by name. Wrap each compile once.
if shutil.which('ccache'):
    for key in ('CC','CXX'):
        env[key]='ccache '+env[key]
