from __future__ import annotations

import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

from setuptools import Distribution, find_packages, setup
from setuptools.command.bdist_wheel import bdist_wheel
from setuptools.command.build_ext import build_ext


ROOT = Path(__file__).resolve().parent


class NativeDistribution(Distribution):
    def has_ext_modules(self) -> bool:
        return True


class NativeWheel(bdist_wheel):
    def get_tag(self) -> tuple[str, str, str]:
        _, _, platform = super().get_tag()
        # The ctypes library is platform-specific, but has no CPython ABI dependency.
        return "py3", "none", platform


class BuildPythonApi(build_ext):
    def run(self) -> None:
        # Editable imports resolve to the checkout, outside the temporary
        # wheel. Build the host library where the checkout loader looks.
        if self.editable_mode or self.inplace:
            self.make("python-library")
            return

        package = Path(self.build_lib) / "melee_sim"
        package.mkdir(parents=True, exist_ok=True)
        self.build_library(package, "", "")
        if sys.platform == "linux" and platform.machine() == "x86_64":
            # Wheels can be cached and reused on other CPUs. Build the
            # selector with the same compiler, without host-specific flags.
            compiler = os.environ.get("HOST_CC", "gcc")
            selector = package / "libmsl_cpu.so"
            subprocess.run(
                [compiler, "-O2", "-fPIC", "-shared", "tools/build/cpu.c", "-o", str(selector)],
                cwd=ROOT, check=True,
            )
            for level in (3, 4):
                self.build_library(package, f"_v{level}", f"-march=x86-64-v{level}")

    def make(self, target: str, *options: str) -> None:
        jobs = [] if "MAKEFLAGS" in os.environ else [f"-j{min(8, os.cpu_count() or 1)}"]
        subprocess.run(
            ["make", "--no-print-directory", *jobs, target, f"PY={sys.executable}", *options],
            cwd=ROOT,
            check=True,
        )

    def build_library(self, package: Path, suffix: str, arch: str) -> None:
        root = ROOT / "build/melee_core" / ("wheel" + suffix)
        self.make("python-wheel", f"BUILD_ROOT={root}", f"RELEASE_ARCH_FLAGS={arch}")
        destination = package / f"libmelee_core{suffix}.so"
        shutil.copy2(root / "python/libmelee_core.so", destination)
        # Keep debug information in the build tree, outside the installed package.
        subprocess.run(["strip", "-S", str(destination)], check=True)


setup(
    packages=find_packages(include=("melee_sim", "tools", "tools.data")),
    include_package_data=False,
    distclass=NativeDistribution,
    cmdclass={"build_ext": BuildPythonApi, "bdist_wheel": NativeWheel},
)
