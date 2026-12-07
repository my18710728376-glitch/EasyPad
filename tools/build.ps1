param(
    [string]$Configuration = "Release",
    [switch]$Clean,
    [switch]$SkipTests,
    [switch]$Release
)

if ($Release -and $Configuration -ne "Release") {
    throw "-Release requires -Configuration Release (got '$Configuration')."
}

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build\msvc"
$releaseDir = Join-Path $root "build\release"

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $candidate = "C:\Program Files\CMake\bin\cmake.exe"
    if (Test-Path $candidate) { $cmake = $candidate }
}
if (-not $cmake) {
    throw "CMake was not found. Install CMake and add it to PATH."
}

$ninja = (Get-Command ninja -ErrorAction SilentlyContinue).Source
if (-not $ninja) {
    $candidate = "C:\Qt\Tools\Ninja\ninja.exe"
    if (Test-Path $candidate) { $ninja = $candidate }
}
if (-not $ninja) {
    throw "Ninja was not found. Install Ninja or add it to PATH."
}

$rcCompiler = $null
$mtTool = $null

$msvcRoot = $env:EASYPAD_MSVC_ROOT
if (-not $msvcRoot) {
    $msvcRoot = Join-Path $env:USERPROFILE ".cache\msvc\Contents\VC\Tools\MSVC\14.44.35207"
}
$sdkInclude = $env:EASYPAD_WINSDK_INCLUDE
if (-not $sdkInclude) {
    $sdkInclude = Join-Path $env:USERPROFILE ".cache\winsdk\pkg\c\Include\10.0.28000.0"
}
$sdkLib = $env:EASYPAD_WINSDK_LIB
if (-not $sdkLib) {
    $sdkLib = Join-Path $env:USERPROFILE ".cache\winsdk_x64\c"
}
$sdkBin = $env:EASYPAD_WINSDK_BIN
if (-not $sdkBin) {
    $sdkBin = Join-Path $env:USERPROFILE ".cache\winsdk\pkg\c\bin\10.0.28000.0\x64"
}

$cachedCl = Join-Path $msvcRoot "bin\Hostx64\x64\cl.exe"
$hasCompiler = (Get-Command cl.exe -ErrorAction SilentlyContinue) -ne $null
if (-not $hasCompiler -and -not (Test-Path $cachedCl)) {
    throw "MSVC was not found. Run this script from a Visual Studio Developer PowerShell, or install VS Build Tools with the C++ workload."
}

if (Test-Path $cachedCl) {
    if (-not $hasCompiler) {
        $env:PATH = (Join-Path $msvcRoot "bin\Hostx64\x64") + ";" + $sdkBin + ";" + $env:PATH
    }
    # cl.exe 已在 PATH 中时也要补足 INCLUDE/LIB：普通 PowerShell 往往只有 cl 路径而没有 SDK 环境变量
    if ((Test-Path $sdkInclude) -and (-not $env:INCLUDE -or $env:INCLUDE.IndexOf((Join-Path $sdkInclude "ucrt"), [StringComparison]::OrdinalIgnoreCase) -lt 0)) {
        $env:INCLUDE = $msvcRoot + "\include;" + $sdkInclude + "\ucrt;" + $sdkInclude + "\um;" + $sdkInclude + "\shared;" + $sdkInclude + "\winrt"
    }
    if ((Test-Path $sdkLib) -and (-not $env:LIB -or $env:LIB.IndexOf((Join-Path $sdkLib "ucrt\x64"), [StringComparison]::OrdinalIgnoreCase) -lt 0)) {
        $env:LIB = $msvcRoot + "\lib\x64;" + $sdkLib + "\ucrt\x64;" + $sdkLib + "\um\x64"
    }
    $env:VSLANG = "1033"

    $candidateRc = Join-Path $sdkBin "rc.exe"
    if (Test-Path $candidateRc) { $rcCompiler = $candidateRc }
    $candidateMt = Join-Path $sdkBin "mt.exe"
    if (Test-Path $candidateMt) { $mtTool = $candidateMt }
}

if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item $buildDir -Recurse -Force
}

$configureArgs = @(
    "-S", $root,
    "-B", $buildDir,
    "-G", "Ninja",
    "-Wno-dev",
    "-DCMAKE_BUILD_TYPE=$Configuration",
    "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded",
    "-DCMAKE_EXE_LINKER_FLAGS=/NODEFAULTLIB:OLDNAMES",
    "-DCMAKE_SHARED_LINKER_FLAGS=/NODEFAULTLIB:OLDNAMES",
    "-DCMAKE_C_COMPILER=cl.exe",
    "-DCMAKE_CXX_COMPILER=cl.exe",
    "-DCMAKE_MAKE_PROGRAM=$ninja",
    "-DEASYPAD_BUILD_APP=ON",
    "-DEASYPAD_BUILD_TESTS=ON"
)
if ($rcCompiler) {
    $configureArgs += "-DCMAKE_RC_COMPILER=$($rcCompiler.Replace('\', '/'))"
}
if ($mtTool) {
    $configureArgs += "-DCMAKE_MT=$($mtTool.Replace('\', '/'))"
}

Write-Host "Configuring EasyPad ($Configuration)..." -ForegroundColor Cyan
& $cmake @configureArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

Write-Host "Building EasyPad..." -ForegroundColor Cyan
& $cmake --build $buildDir --target EasyPad -j 8
if ($LASTEXITCODE -ne 0) { throw "Build failed." }

if (-not $SkipTests) {
    Write-Host "Building and running unit tests..." -ForegroundColor Cyan
    & $cmake --build $buildDir --target easypad_tests -j 8
    if ($LASTEXITCODE -ne 0) { throw "Test build failed." }

    $ctest = (Get-Command ctest -ErrorAction SilentlyContinue).Source
    if (-not $ctest) {
        $candidate = "C:\Program Files\CMake\bin\ctest.exe"
        if (Test-Path $candidate) { $ctest = $candidate }
    }
    if (-not $ctest) { throw "CTest was not found." }

    & $ctest --test-dir $buildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Unit tests failed." }
}

$exe = Join-Path $buildDir "src\app\EasyPad.exe"
Write-Host "Done: $exe" -ForegroundColor Green

# -Release：构建成功后把 exe 与项目文档打包到 build\release，并生成版本化压缩包
if ($Release) {
    $changelogPath = Join-Path $root "CHANGELOG.md"
    $readmePath = Join-Path $root "README.md"
    $version = $null

    # 优先取更新日志顶部的版本号（实际发布版本），失败时回退 README 当前版本
    if (Test-Path -LiteralPath $changelogPath -PathType Leaf) {
        $changelogText = [System.IO.File]::ReadAllText($changelogPath, [System.Text.Encoding]::UTF8)
        $match = [regex]::Match($changelogText, '(?m)^##\s+(\d+\.\d+\.\d+)(?:\s|$)')
        if ($match.Success) { $version = $match.Groups[1].Value }
    }
    if (-not $version -and (Test-Path -LiteralPath $readmePath -PathType Leaf)) {
        $readmeText = [System.IO.File]::ReadAllText($readmePath, [System.Text.Encoding]::UTF8)
        $match = [regex]::Match($readmeText, '\*\*(\d+\.\d+\.\d+)\*\*')
        if ($match.Success) { $version = $match.Groups[1].Value }
    }
    if (-not $version) {
        throw "Unable to determine release version from CHANGELOG.md or README.md."
    }

    $releaseFiles = @(
        @{ Source = $exe;                            Name = "EasyPad.exe" },
        @{ Source = $readmePath;                     Name = "README.md" },
        @{ Source = (Join-Path $root "LICENSE");      Name = "LICENSE" }
    )

    # 复制前先校验全部源文件，避免生成不完整的 release 目录
    foreach ($item in $releaseFiles) {
        if (-not (Test-Path -LiteralPath $item.Source -PathType Leaf)) {
            throw "Release source missing: $($item.Source)"
        }
    }

    New-Item -ItemType Directory -Force -Path $releaseDir | Out-Null
    # 旧版打包流程会放入 CHANGELOG.md，这里显式清理，确保 release 目录不再包含它
    $staleChangelog = Join-Path $releaseDir "CHANGELOG.md"
    if (Test-Path -LiteralPath $staleChangelog -PathType Leaf) {
        Remove-Item -LiteralPath $staleChangelog -Force -ErrorAction Stop
    }

    foreach ($item in $releaseFiles) {
        $target = Join-Path $releaseDir $item.Name
        $sourceHash = (Get-FileHash -LiteralPath $item.Source -Algorithm SHA256).Hash
        # 内容相同则跳过复制：release 目录中的 exe 可能正被运行，避免无谓占用冲突
        if (Test-Path -LiteralPath $target -PathType Leaf) {
            $targetHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
            if ($sourceHash -eq $targetHash) { continue }
        }
        Copy-Item -LiteralPath $item.Source -Destination $target -Force -ErrorAction Stop
    }

    # 复制后按哈希核对目标文件，确保 release 目录内容完整且与源文件一致
    foreach ($item in $releaseFiles) {
        $target = Join-Path $releaseDir $item.Name
        if (-not (Test-Path -LiteralPath $target -PathType Leaf)) {
            throw "Release file missing after copy: $target"
        }
        $sourceHash = (Get-FileHash -LiteralPath $item.Source -Algorithm SHA256).Hash
        $targetHash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
        if ($sourceHash -ne $targetHash) {
            throw "Release file content mismatch: $target"
        }
    }

    # 生成 EasyPad-<版本号>.zip，压缩包位于 release 目录内且只含上述三个文件
    $zipPath = Join-Path $releaseDir "EasyPad-$version.zip"
    if (Test-Path -LiteralPath $zipPath -PathType Leaf) {
        Remove-Item -LiteralPath $zipPath -Force -ErrorAction Stop
    }
    $packagePaths = @($releaseFiles | ForEach-Object { Join-Path $releaseDir $_.Name })
    Compress-Archive -LiteralPath $packagePaths -DestinationPath $zipPath -CompressionLevel Optimal -ErrorAction Stop
    if (-not (Test-Path -LiteralPath $zipPath -PathType Leaf)) {
        throw "Release archive was not created: $zipPath"
    }

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        $names = @($archive.Entries | ForEach-Object { $_.FullName })
        foreach ($item in $releaseFiles) {
            if ($names -notcontains $item.Name) {
                throw "Release archive missing: $($item.Name)"
            }
        }
        if ($names -contains "CHANGELOG.md") {
            throw "Release archive must not contain CHANGELOG.md"
        }
    }
    finally {
        $archive.Dispose()
    }

    Write-Host "Packaged release: $releaseDir ($([System.IO.Path]::GetFileName($zipPath)))" -ForegroundColor Green
}
