# 只在隔离的受保护 Windows 签名作业中使用。禁止执行下载目录内的程序。
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('payload', 'installer')]
    [string] $Stage
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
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
    $trust = Get-Content -Raw -Encoding utf8 -LiteralPath "$PSScriptRoot\..\..\config\update-trust.json" | ConvertFrom-Json
    $pin = $certificate.GetCertHashString('SHA256').ToLowerInvariant()
    if (!$certificate.HasPrivateKey -or $pin -cnotin $trust.publishers -or $pin -cin $trust.revoked) {
        throw 'Untrusted code signing certificate'
    }
    # 文件列表固定，不把网络输入当作命令或选择表达式。
    $paths = if ($Stage -eq 'installer') {
        $env:SIGNED_FILE
    } else {
        foreach ($exe in 'easykiconverter.exe', 'easyki-log-worker.exe', 'easyki-update-worker.exe') {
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
