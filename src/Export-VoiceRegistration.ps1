param([Parameter(Mandatory)][string]$Root,[Parameter(Mandatory)][string]$Specification)
$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[System.Text.UTF8Encoding]::new($false)
. "$PSScriptRoot/Register-VoiceModels.ps1"
Get-RegisteredVoiceModels -Root $Root -Specification $Specification | ConvertTo-Json -Depth 20 -Compress
