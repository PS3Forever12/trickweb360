# SPDX-License-Identifier: GPL-2.0-only
# Один вызов = один «рейс» без флешки: залить сборку по сети, запустить,
# прочитать живой журнал по UDP и снять кадр с экрана.
#
#   .\deploy360.ps1 -Xex E:\TrickWeb360-net-fault-2\TrickWeb360-day2-1.xex `
#                   -AssetsDir E:\TrickWeb360-net-fault-2 -Seconds 60
#
# Нужно: XBDM на приставке (порт 730) и разрешённый входящий UDP на порту 7301.
param(
    [Parameter(Mandatory = $true)][string]$Xex,
    [string]$Console = '192.168.31.122',
    [string]$Dir = 'HDD:\TrickWeb360',
    [string]$AssetsDir = '',
    [int]$UdpPort = 7301,
    [int]$Seconds = 60,
    [string]$Log = (Join-Path $env:TEMP 'trickweb360-live.log'),
    [string]$Shot = (Join-Path $env:TEMP 'trickweb360-shot')
)

$ErrorActionPreference = 'Stop'
$tool = Join-Path $PSScriptRoot 'xbdm360.py'
if (-not (Test-Path $tool)) { throw "нет $tool" }

$assets = @()
if ($AssetsDir) {
    $assets = Get-ChildItem -Path $AssetsDir -File |
        Where-Object { $_.Extension -in '.ttf', '.pem' } |
        ForEach-Object { $_.FullName }
}

$arguments = @($tool, 'deploy', '--host', $Console, '--dir', $Dir, '--xex', $Xex,
               '--udp', $UdpPort, '--seconds', $Seconds, '--log', $Log)
if ($assets.Count) {
    $arguments += '--assets'
    $arguments += $assets
}

& py @arguments
if ($LASTEXITCODE -ne 0) { throw "deploy завершился с кодом $LASTEXITCODE" }

& py $tool shot $Console $Shot
Write-Host "журнал: $Log"
Write-Host "кадр:   $Shot.png"
