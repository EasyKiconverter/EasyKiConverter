# 只在一次性 GitHub 托管运行器上验证测试签名，不执行返回的程序。
param(
    [Parameter(Mandatory)]
    [ValidateSet('prepare', 'payload', 'installer')]
    [string] $Stage
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (!$IsWindows -or $env:GITHUB_ACTIONS -cne 'true' -or $env:TEST_RUNNER -cne 'github-hosted' -or
    $env:GITHUB_EVENT_NAME -cne 'workflow_dispatch' -or $env:UPDATE_CPU -cnotin @('x86_64', 'arm64')) {
    throw 'Expected a manual run on GitHub-hosted Windows'
}
if ($env:TEST_PIN -notmatch '\A[0-9a-fA-F]{64}\z') { throw 'Set SIGNPATH_TEST_CERT_SHA256 to the test certificate SHA-256 fingerprint' }
$pin = $env:TEST_PIN.ToLowerInvariant()
$trust = Get-Content -Raw -LiteralPath "$PSScriptRoot\..\..\config\update-trust.json" | ConvertFrom-Json
if ($pin -in $trust.publishers -or $pin -in $trust.revoked) { throw 'Production or revoked certificate is not a test certificate' }

# 复制校验器及独立的测试信任文件，不写入工作区的生产配置。
$sandbox = Join-Path $env:RUNNER_TEMP 'signpath-check'
$verifier = "$sandbox\tools\python\sign_windows.ps1"
if ($Stage -eq 'prepare') {
    $version = (Get-Content -LiteralPath "$PSScriptRoot\..\..\VERSION.txt" -Raw).Trim()
    if ($version -notmatch '\A\d+\.\d+\.\d+\z') { throw 'Installer tests require a stable version number' }
    New-Item -ItemType Directory -Path "$sandbox\tools\python", "$sandbox\config" | Out-Null
    Copy-Item -LiteralPath "$PSScriptRoot\sign_windows.ps1" -Destination $verifier
    @{ publishers = @($pin); revoked = @($trust.revoked) } | ConvertTo-Json |
        Set-Content -LiteralPath "$sandbox\config\update-trust.json" -Encoding utf8
    "VERSION=$version" >> $env:GITHUB_ENV
    "PAYLOAD=$env:RUNNER_TEMP\windows-input" >> $env:GITHUB_ENV
    "SIGNED_FILE=$sandbox\EasyKiConverter-$version-TEST-ONLY-windows-$env:UPDATE_CPU-installer.exe" >> $env:GITHUB_ENV
    return
}

$directory = Join-Path $env:RUNNER_TEMP "signpath-$Stage"
$name = if ($Stage -eq 'payload') { 'easykiconverter.exe' } else { [IO.Path]::GetFileName($env:SIGNED_FILE) }
$cert = (Get-AuthenticodeSignature -LiteralPath (Join-Path $directory $name)).SignerCertificate
if (!$cert -or $cert.GetCertHashString('SHA256') -ine $pin -or $cert.Subject -cne $cert.Issuer) {
    throw 'Expected the pinned self-signed SignPath test certificate'
}
# 仅在验签时信任预先核对的测试证书，已有信任项不做改动。
$store = [Security.Cryptography.X509Certificates.X509Store]::new('Root', 'LocalMachine')
$added = $false
try {
    $store.Open('ReadWrite')
    if (!$store.Certificates.Contains($cert)) {
        $store.Add($cert)
        $added = $true
    }
    & $verifier -Stage $Stage -SignedDirectory $directory
} finally {
    try { if ($added) { $store.Remove($cert) } } finally { $store.Dispose() }
}

if ($Stage -eq 'payload') {
    # 清除便携版专用清单，在签名后的同一批文件上生成安装版分发信息。
    Remove-Item -LiteralPath "$env:PAYLOAD\EasyKiConverter.files"
    python "$PSScriptRoot\update_distribution.py" "$env:PAYLOAD" "$env:VERSION" "$env:UPDATE_CPU" installer --check-pe
    if ($LASTEXITCODE -ne 0) { throw 'Invalid installer payload' }
    $compiler = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6\ISCC.exe'
    $base = [IO.Path]::GetFileNameWithoutExtension($env:SIGNED_FILE)
    & $compiler "/DTargetArch=$env:UPDATE_CPU" "/DMyAppVersion=$env:VERSION" "/DSourceDir=$env:PAYLOAD" `
        "/DAppIconPath=$PWD\resources\icons\app_icon.ico" "/DLicensePath=$PWD\LICENSE" `
        "/O$sandbox" "/F$base" "$PWD\resources\windows_setup.iss"
    if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $env:SIGNED_FILE -PathType Leaf)) { throw 'Installer build failed' }
}
