# Finds the C++ compiler and the Windows SDK: the newest installed ones, or the folders in VC_TOOLS and WINDOWS_KIT_VERSION.
import os, pathlib, sys
number = lambda p: [int(x) if x.isdigit() else 0 for x in p.name.split('.')]
def newest(found, what):
    found = sorted(found, key=number); return found[-1] if found else sys.exit(f'{what} not found. Install "Desktop development with C++" from the Visual Studio Installer.')
homes = [pathlib.Path(os.environ.get(v, d)) for v, d in (('ProgramFiles', 'C:/Program Files'), ('ProgramFiles(x86)', 'C:/Program Files (x86)'))]
VC = pathlib.Path(os.environ['VC_TOOLS']) if os.environ.get('VC_TOOLS') else newest([p for h in homes for p in h.glob('Microsoft Visual Studio/*/*/VC/Tools/MSVC/*') if (p / 'bin/Hostx64/x64/cl.exe').exists()], 'Visual C++')
KIT = homes[1] / 'Windows Kits/10'
V = os.environ.get('WINDOWS_KIT_VERSION') or newest([p for p in (KIT / 'Include').glob('10.*') if (KIT / 'Lib' / p.name / 'um/x64').exists() and (KIT / 'bin' / p.name / 'x64/rc.exe').exists()], 'Windows SDK').name
env = dict(os.environ, INCLUDE=';'.join(map(str, [VC / 'include', *(KIT / 'Include' / V / d for d in ('ucrt', 'um', 'shared', 'winrt'))])),
           LIB=';'.join(map(str, [VC / 'lib/x64', *(KIT / 'Lib' / V / d / 'x64' for d in ('ucrt', 'um'))])), PATH=f"{VC / 'bin/Hostx64/x64'};{os.environ['PATH']}")
if __name__ == '__main__': print(VC, KIT, V, sep='\n')
