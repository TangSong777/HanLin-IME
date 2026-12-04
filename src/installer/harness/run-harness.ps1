#Requires -Version 7.0
[CmdletBinding()]
param(
    [string]$WorkRoot = (Join-Path ([IO.Path]::GetTempPath()) ('HanLin-Wizard-Probe-' + [guid]::NewGuid().ToString('N')))
)

$ErrorActionPreference = 'Stop'
$WorkRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WorkRoot)
if (Test-Path -LiteralPath $WorkRoot) { throw "测试目录必须是新目录：$WorkRoot" }
$iscc = (Get-Command ISCC.exe -CommandType Application -ErrorAction SilentlyContinue).Source
if (-not $iscc) {
    $programFiles32 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
    $iscc = @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe",
              "$programFiles32\Inno Setup 6\ISCC.exe",
              "$env:ProgramFiles\Inno Setup 6\ISCC.exe") |
        Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
}
if (-not $iscc) { throw '找不到 ISCC.exe，请使用 Inno Setup 6.6 或更新版本。' }

function Assert-Probe([bool]$Condition, [string]$Description) {
    if (-not $Condition) { throw $Description }
    Write-Host "PASS $Description"
}

function Invoke-Probe([string]$Installer, [string]$Destination, [string]$LogPath) {
    $arguments = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/LANG=english',
        ('/DIR="{0}"' -f $Destination), ('/LOG="{0}"' -f $LogPath))
    $child = Start-Process -FilePath $Installer -ArgumentList $arguments -WindowStyle Hidden -PassThru
    try {
        if (-not $child.WaitForExit(30000)) { throw "安装验证超时：$LogPath" }
        return $child.ExitCode
    } finally {
        if (-not $child.HasExited) { Stop-Process -InputObject $child }
        $child.Dispose()
    }
}

$null = New-Item -ItemType Directory -Path $WorkRoot
$payload = Join-Path $WorkRoot 'package.txt'
[IO.File]::WriteAllText($payload, 'HanLin setup fixture')
$markers = [ordered]@{ IME = 'HanLinHost.exe'; Notes = 'HanLin-Notes.exe'; ToDo = 'HanLin-ToDo.exe' }

foreach ($product in $markers.Keys) {
    $buildLog = Join-Path $WorkRoot "$product-build.log"
    & $iscc "/DHarnessRoot=$WorkRoot" "/DHanLinProduct=$product" (Join-Path $PSScriptRoot 'Harness.iss') *> $buildLog
    if ($LASTEXITCODE -ne 0) { throw "安装验证装置编译失败：$buildLog" }

    $installer = Join-Path $WorkRoot "Wizard-$product.exe"
    $destination = Join-Path $WorkRoot "$product 安装与更新"
    $exitCode = Invoke-Probe $installer $destination (Join-Path $WorkRoot "$product-fresh.log")
    $installed = Join-Path $destination 'package.txt'
    $packageHash = (Get-FileHash -LiteralPath $payload).Hash
    Assert-Probe ($exitCode -eq 0 -and (Test-Path -LiteralPath $installed -PathType Leaf) -and
        (Get-FileHash -LiteralPath $installed).Hash -eq $packageHash) "$product 全新安装写入所选目录"

    [IO.File]::WriteAllText((Join-Path $destination $markers[$product]), 'same product marker')
    $null = New-Item -ItemType Directory -Path (Join-Path $destination 'Data')
    $userData = Join-Path $destination 'Data\用户数据.txt'
    [IO.File]::WriteAllText($userData, '用户资料验证样本')
    $originalHash = (Get-FileHash -LiteralPath $userData).Hash
    [IO.File]::WriteAllText($installed, 'old installer payload')
    $exitCode = Invoke-Probe $installer $destination (Join-Path $WorkRoot "$product-upgrade.log")
    Assert-Probe ($exitCode -eq 0 -and (Get-FileHash -LiteralPath $installed).Hash -eq $packageHash -and
        (Get-FileHash -LiteralPath $userData).Hash -eq $originalHash) "$product 覆盖同款并保留数据"

    $foreign = [ordered]@{}
    foreach ($other in $markers.Keys) {
        if ($other -ne $product) { $foreign[$other] = $markers[$other] }
    }
    if ($product -eq 'IME') { $foreign['Weasel'] = 'WeaselServer.exe' }
    else { $foreign['ToolsOnly'] = 'HanLinTools.exe' }

    foreach ($other in $foreign.Keys) {
        $destination = Join-Path $WorkRoot "$product 拒绝 $other"
        $null = New-Item -ItemType Directory -Path $destination
        $marker = Join-Path $destination $foreign[$other]
        [IO.File]::WriteAllText($marker, "$other existing application")
        $markerHash = (Get-FileHash -LiteralPath $marker).Hash
        $log = Join-Path $WorkRoot "$product-conflict-$other.log"
        $exitCode = Invoke-Probe $installer $destination $log
        Assert-Probe ($exitCode -eq 7 -and -not (Test-Path -LiteralPath (Join-Path $destination 'package.txt')) -and
            (Get-FileHash -LiteralPath $marker).Hash -eq $markerHash -and
            (Select-String -LiteralPath $log -SimpleMatch 'The selected folder contains' -Quiet)) "$product 拒绝写入 $other 目录"
    }
}
