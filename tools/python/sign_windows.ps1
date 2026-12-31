# 只在隔离的受保护 Windows 签名作业中使用。禁止执行下载目录内的程序。
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('payload', 'installer')]
    [string] $Stage,
    [string] $SignedDirectory
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$trust = Get-Content -Raw -Encoding utf8 -LiteralPath "$PSScriptRoot\..\..\config\update-trust.json" | ConvertFrom-Json
$names = @('easykiconverter.exe', 'easyki-log-worker.exe', 'easyki-update-worker.exe')
if ($SignedDirectory) {
    # 仅取回本项目的固定入口，禁止签名服务的返回包替换 DLL、配置或其他文件。
    if ($Stage -eq 'installer') {
        $names = @([IO.Path]::GetFileName($env:SIGNED_FILE))
    }
    $folder = Get-Item -LiteralPath $SignedDirectory -Force
    if (!$folder.PSIsContainer -or ($folder.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Invalid signed directory' }
    $items = @(Get-ChildItem -LiteralPath $SignedDirectory -Force)
    if ($items.Count -ne $names.Count) { throw 'Unexpected signed file count' }
    foreach ($entry in $items) {
        if ($entry.Name -cnotin $names -or $entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Unexpected signed artifact'
        }
        $version = $entry.VersionInfo
        # Inno Setup 的版本资源以空格补齐固定宽度，仅去除字段尾部的填充。
        if ($version.ProductName.TrimEnd(' ') -cne 'EasyKiConverter' -or $version.ProductVersion.TrimEnd(' ') -cne $env:VERSION -or
            ($Stage -eq 'payload' -and $version.OriginalFilename -cne $entry.Name)) { throw 'Wrong signed product' }
        $verified = Get-AuthenticodeSignature -LiteralPath $entry.FullName
        if ($verified.Status -ne 'Valid' -or !$verified.SignerCertificate -or !$verified.TimeStamperCertificate) {
            throw 'Invalid or untimestamped signature'
        }
        $pin = $verified.SignerCertificate.GetCertHashString('SHA256').ToLowerInvariant()
        if ($pin -cnotin $trust.publishers -or $pin -cin $trust.revoked) { throw 'Unexpected signer' }
    }
    foreach ($name in $names) {
        $destination = if ($Stage -eq 'installer') { $env:SIGNED_FILE } else { Join-Path $env:PAYLOAD $name }
        $target = Get-Item -LiteralPath $destination -Force
        if ($target.PSIsContainer -or ($target.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Invalid destination' }
        $source = Join-Path $SignedDirectory $name
        Copy-Item -LiteralPath $source -Destination $destination -Force
        if ((Get-FileHash -LiteralPath $source).Hash -cne (Get-FileHash -LiteralPath $destination).Hash) {
            throw 'Signed copy mismatch'
        }
    }
    return
}
$certificate = $null
try {
    # 从当前步骤环境直接加载，不将 PFX、密码或私钥写入构建目录或参数。
    if (!$env:WINDOWS_SIGNING_PFX -or !$env:WINDOWS_SIGNING_PASSWORD) { throw 'Missing signing credentials' }
    try {
        $certificate = [Security.Cryptography.X509Certificates.X509Certificate2]::new(
            [Convert]::FromBase64String($env:WINDOWS_SIGNING_PFX),
            $env:WINDOWS_SIGNING_PASSWORD,
            [Security.Cryptography.X509Certificates.X509KeyStorageFlags]::UserKeySet
        )
    } catch {
        throw 'Invalid signing credentials'
    } finally {
        $env:WINDOWS_SIGNING_PASSWORD = $null
        $env:WINDOWS_SIGNING_PFX = $null
    }
    # 工具和公钥来自同一可信提交，不能由待签名的制品指定。
    $pin = $certificate.GetCertHashString('SHA256').ToLowerInvariant()
    if (!$certificate.HasPrivateKey -or $pin -cnotin $trust.publishers -or $pin -cin $trust.revoked) {
        throw 'Untrusted code signing certificate'
    }
    # 文件列表固定，不把网络输入当作命令或选择表达式。
    $paths = if ($Stage -eq 'installer') {
        $env:SIGNED_FILE
    } else {
        foreach ($exe in $names) {
            Join-Path $env:PAYLOAD $exe
        }
    }
    foreach ($path in $paths) {
        $entry = Get-Item -LiteralPath $path -Force
        if ($entry.PSIsContainer -or ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Invalid file for signing'
        }
        # 证书链验证不通过时拒绝分发，即使签名操作本身已成功。
        $signed = Set-AuthenticodeSignature -LiteralPath $path -Certificate $certificate -HashAlgorithm SHA256 -IncludeChain NotRoot
        $verified = Get-AuthenticodeSignature -LiteralPath $path
        if ($signed.Status -ne 'Valid' -or $verified.Status -ne 'Valid' -or
            $verified.SignerCertificate.GetCertHashString('SHA256').ToLowerInvariant() -cne $pin) {
            throw 'Windows signature verification failed'
        }
    }
} finally {
    if ($certificate) { $certificate.Dispose() }
}
