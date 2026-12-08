import glob
import os
import sys
import sysconfig

from setuptools import Extension, setup


def boost_library_dirs():
    dirs = {"/usr/lib", "/usr/local/lib", "/usr/lib64"}
    libdir = sysconfig.get_config_var("LIBDIR")
    if libdir:
        dirs.add(libdir)
    multiarch = sysconfig.get_config_var("MULTIARCH")
    if multiarch:
        dirs.add(os.path.join("/usr/lib", multiarch))
        dirs.add(os.path.join("/usr/local/lib", multiarch))
    return sorted(d for d in dirs if os.path.isdir(d))


def find_boost_python():
    major_minor = "%d%d" % (sys.version_info.major, sys.version_info.minor)
    candidates = [
        "boost_python" + major_minor,
        "boost_python-py" + major_minor,
        "boost_python%d" % sys.version_info.major,
        "boost_python3",
        "boost_python",
    ]
    dirs = boost_library_dirs()
    for candidate in candidates:
        for lib_dir in dirs:
            if glob.glob(os.path.join(lib_dir, "lib%s.so*" % candidate)):
                return candidate, [lib_dir]
    return candidates[0], ["/usr/lib", "/usr/local/lib"]


boost_lib, boost_dirs = find_boost_python()

bml_extension = Extension(
    "bml",
    define_macros=[("MAJOR_VERSION", "1"), ("MINOR_VERSION", "0")],
    include_dirs=["sab_parser"],
    libraries=[boost_lib],
    library_dirs=boost_dirs,
    sources=["python/bml.cc", "sab_parser/bml.c"],
)

setup(ext_modules=[bml_extension])
