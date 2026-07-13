from __future__ import annotations

from pathlib import Path

from setuptools import find_packages, setup
from wheel.bdist_wheel import bdist_wheel as _bdist_wheel


class bdist_wheel(_bdist_wheel):
    def finalize_options(self) -> None:
        super().finalize_options()
        self.root_is_pure = False
        self.plat_name_supplied = True
        if not self.plat_name:
            self.plat_name = "win_amd64"

    def get_tag(self) -> tuple[str, str, str]:
        _python, _abi, platform = super().get_tag()
        return "py3", "none", platform


setup(
    name="wincap",
    version="0.2.0",
    description="Windows window and game capture library with Python API and native backend.",
    long_description=Path("README.md").read_text(encoding="utf-8"),
    long_description_content_type="text/markdown",
    author="Spartan859",
    license="GPL-2.0-only",
    license_files=["LICENSE", "THIRD_PARTY_NOTICES.md"],
    url="https://github.com/Spartan859/wincap",
    project_urls={
        "Source": "https://github.com/Spartan859/wincap",
        "Issues": "https://github.com/Spartan859/wincap/issues",
    },
    packages=find_packages(),
    include_package_data=True,
    package_data={
        "wincap": [
            "native/*",
            "vendor/obs-win-capture/*",
        ],
    },
    install_requires=["numpy>=1.24"],
    extras_require={
        "debug": ["opencv-python>=4.8"],
    },
    python_requires=">=3.10",
    classifiers=[
        "Development Status :: 3 - Alpha",
        "Environment :: Win32 (MS Windows)",
        "Intended Audience :: Developers",
        "Operating System :: Microsoft :: Windows",
        "Programming Language :: C++",
        "Programming Language :: Python :: 3",
        "Programming Language :: Python :: 3 :: Only",
        "Topic :: Multimedia :: Graphics :: Capture :: Screen Capture",
        "Topic :: Software Development :: Libraries :: Python Modules",
    ],
    keywords=["windows", "capture", "screenshot", "hwnd", "ocr", "automation"],
    cmdclass={"bdist_wheel": bdist_wheel},
)
