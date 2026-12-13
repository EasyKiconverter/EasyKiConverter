<h1 align="center">EasyKiConverter</h1>
<p align="center">
  <a href="README_en.md">English</a> | <a href="README.md">中文</a>
</p>


<p align="center">
    <a href="https://flathub.org/apps/details/io.github.tangsangsimida.easykiconverter"><img width="200" alt="Download on Flathub" src="https://flathub.org/assets/badges/flathub-badge-i-en.svg"/></a>
    <br/>
    <img src="https://github.com/EasyKiconverter/EasyKiConverter/actions/workflows/build.yml/badge.svg" alt="Build Status" />
    <img src="https://github.com/EasyKiconverter/EasyKiConverter/actions/workflows/security.yml/badge.svg" alt="Security Scan" />
    <img src="https://img.shields.io/github/v/release/EasyKiconverter/EasyKiConverter" alt="GitHub release" />
    <img src="https://img.shields.io/github/downloads/EasyKiconverter/EasyKiConverter/total" alt="GitHub downloads (total)" />
    <img src="https://img.shields.io/github/license/EasyKiconverter/EasyKiConverter" alt="License" />
    <img src="https://img.shields.io/github/stars/EasyKiconverter/EasyKiConverter" alt="Stars" />
    <img src="https://img.shields.io/github/issues/EasyKiconverter/EasyKiConverter" alt="Issues" />
</p>



**EasyKiConverter** is a modern C++ desktop tool based on Qt 6 and MVVM architecture, designed for electronics engineers to convert LCSC and EasyEDA component data into symbol libraries, footprint libraries, and independent 3D model files for multiple EDA targets. It supports both GUI and CLI modes.

## Key Features

*   **Multiple Export Targets**: Export EasyEDA component data to formats for KiCad, Altium Designer, LibrePCB, Horizon EDA, Xpedition, Allegro PCB, PADS, Eagle, P-CAD, CADSTAR, and OrCAD Capture. Support for symbols, footprints, device associations, and 3D models varies by format; see the release notes for the features available in your version.
*   **Multi-unit Symbols**: Support for multi-unit symbol conversion.
*   **Efficient Batch Processing**: Multi-threaded parallel conversion and BOM file import support, fully utilizing multi-core performance.
*   **Modern Experience**: Fluid UI based on Qt Quick, supporting dark/light theme switching.
*   **Smart Configuration**: Real-time auto-save of settings, supporting breakpoint memory and debug mode state restoration.
*   **Smart Assistance**: Support for intelligent extraction of component IDs from clipboard.
*   **LCSC Preview Images**: Automatically fetch LCSC component preview images, supporting thumbnail display and hover preview.
*   **CLI Mode**: Pure command-line mode for batch processing and automation scripts.

## Quick Start

### Installation

Starting with 3.2, X.Y marks a feature release and X.Y.Z a maintenance release. RC freezes ordinary features. Nightly is for testing. The application checks only for stable updates by default. [Versioning and releases](docs/developer/VERSIONING_en.md)

[Stable download](https://github.com/EasyKiconverter/EasyKiConverter/releases/latest) · [Nightly test builds](https://github.com/EasyKiconverter/EasyKiConverter/releases/tag/nightly) (available after the first successful publication). Nightly builds use separate settings. The macOS build is ad hoc signed and not notarized.

Choose a package for your platform.

*   **Windows**: x86_64 and arm64 builds are available. Intel/AMD 64-bit devices should use filenames containing `windows-x86_64`; Windows on Arm devices should use `windows-arm64`. Both architectures provide `.exe` installers, `.zip` portable packages, and `.msix` packages.
*   **Linux**: Download the x86_64/ARM64 `.AppImage`. LoongArch64 currently requires separate build infrastructure and is not included in official release packages yet.
*   **macOS**: Download `.dmg` image file.
*   **Arch Linux**: `yay -S easykiconverter`

### Build from Source
If you are a developer or wish to compile yourself, please refer to the [Build Guide](docs/developer/BUILD_en.md).

## Documentation

**User Guide**
*   [Getting Started](docs/user/GETTING_STARTED.md) | [User Manual](docs/user/USER_GUIDE.md) | [FAQ](docs/user/FAQ.md)
*   [Detailed Features](docs/user/FEATURES.md)

**Developer Resources**

*   [Contributing Guide](docs/developer/CONTRIBUTING.md) | [Architecture](docs/developer/ARCHITECTURE.md) | [Build Guide](docs/developer/BUILD.md)


## Contribution & Acknowledgment

### Contributors

We thank the following developers for their contributions to EasyKiConverter:

<a href="https://github.com/EasyKiconverter/EasyKiConverter/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=EasyKiconverter/EasyKiConverter&max=50" />
</a>

Issues and Pull Requests are welcome! Please see the [Contributing Guide](docs/developer/CONTRIBUTING.md) for details.

## License

This project is licensed under **GPL-3.0**. See the [LICENSE](LICENSE) file for details.
