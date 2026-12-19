# Building OpenRGB Fixed

Clone this fork with its bundled upstream dependencies.

```sh
git clone https://github.com/kylejduan/OpenRGB-Fixed.git
cd OpenRGB-Fixed
```

## Regression tests: no RGB hardware or Qt required

Install a C++17 compiler, CMake 3.16 or newer, and a build tool. Run the
following commands from the repository root.

```sh
cmake -S tests -B build/regression -DCMAKE_BUILD_TYPE=Debug
cmake --build build/regression --config Debug --parallel
ctest --test-dir build/regression -C Debug --output-on-failure
```

With GCC or Clang on Linux, add `-DOPENRGB_FIXED_SANITIZERS=ON` when configuring
to enable AddressSanitizer and UndefinedBehaviorSanitizer. Tests keep assertions
enabled even when built in Release mode.

## Windows x64

The release workflow uses Visual Studio 2022, Qt 5.15.2 for MSVC 2019 x64, and
jom 1.1.4. The repository supplies the HIDAPI, libusb, and PawnIO client files.
Install Visual Studio's C++ desktop build tools and the matching Qt package.
Open a Developer PowerShell with `cl.exe`, `qmake.exe`, and `windeployqt.exe`
available on PATH.

```powershell
.\scripts\package-windows.ps1
```

The script downloads a hash-verified jom binary from Qt, builds OpenRGB, deploys
the Qt runtime libraries, and produces `build/dist/OpenRGB-Fixed-Windows-x64.zip`
with a SHA256 file and source revision manifest. It does not install drivers,
change services, or create a startup task.

## Linux: Ubuntu 24.04

```sh
sudo apt-get update
sudo apt-get install build-essential qtbase5-dev qt5-qmake qttools5-dev-tools \
  libusb-1.0-0-dev libhidapi-dev libmbedtls-dev pkgconf
mkdir -p build/application
cd build/application
qmake ../../OpenRGB.pro CONFIG-=debug_and_release CONFIG+=release
make -j2
./openrgb --version
```

Follow the upstream [USB access](USBAccess.md), [udev rules](UdevRules.md), and
[SMBus access](SMBusAccess.md) instructions for physical hardware access.
The Linux CI build is a build check, not a portable AppImage.

## macOS

The macOS 15 CI job installs dependencies with Homebrew. Run the regression
tests above after installing them. From the repository root, build and check
the app with the same commands as CI.

```sh
brew install qt@5 hidapi libusb mbedtls@3
mkdir -p build/application
cd build/application
"$(brew --prefix qt@5)/bin/qmake" ../../OpenRGB.pro CONFIG-=debug_and_release CONFIG+=release
make -j3
./OpenRGB.app/Contents/MacOS/OpenRGB --version
```

The [build workflow](https://github.com/kylejduan/OpenRGB-Fixed/actions/workflows/build.yml)
runs regression tests,
builds the application and checks its version on Windows, Ubuntu and macOS.
Physical receiver recovery on macOS remains untested. For FreeBSD and other
Linux distributions see the [upstream instructions](Compiling.md), using
this fork's clone URL.

## Release packaging

Run **Build and tests** manually on `main` to produce the Windows ZIP, the
dependency source ZIP and their SHA256 files. The two workflow artifacts
expire after one day. Automatic builds skip the uploads. After all three
platforms pass, a separate job creates a signed GitHub build attestation for
the four downloads and the executable extracted from the Windows ZIP.

To reproduce the dependency ZIP, check out the release tag and run
`python3 scripts/package-sources.py` with Python 3.9 or later and curl.
The script checks every download against the
hashes pinned in `scripts/third-party-sources.json`, includes the license
notices and writes the version and source commit into the archive README.
Use `--source-dir PATH` for previously downloaded tarballs. Outputs go to
`build/dist` by default.

## Verify a release

For fixed.15 and later, use a current [GitHub CLI](https://cli.github.com/manual/gh_attestation_verify)
to check that the download came from this project's workflow at the published
commit. From the download directory, set the tag to the version you downloaded
and run these PowerShell commands before extracting the ZIP.

```powershell
$repo = 'kylejduan/OpenRGB-Fixed'
$tag = 'v1.0rc3.1-fixed.15'
$revision = gh api "repos/$repo/commits/$tag" --jq .sha
if ($LASTEXITCODE -ne 0 -or !$revision) { throw 'Cannot resolve release tag' }
gh attestation verify OpenRGB-Fixed-Windows-x64.zip --repo $repo --signer-workflow "$repo/.github/workflows/build.yml" --source-digest $revision
if ($LASTEXITCODE -ne 0) { throw 'Release verification failed' }
```

To verify a different file, substitute the path to `OpenRGB.exe`,
`OpenRGB-Fixed-Third-Party-Sources.zip` or either checksum file.
GitHub verifies the build provenance. Windows checks publisher identity
separately through Authenticode. The current build has no Authenticode signature.

## Updating the fork

Keep upstream imports separate from local corrections. When changing the
upstream base, review both lifetime fixes, run the regression suite and full
builds, and repeat real rescans, profile changes, and clean exits with shared
receiver devices enabled. Preserve a working release for rollback. New upstream
device support is not automatically included in this pinned fork.
