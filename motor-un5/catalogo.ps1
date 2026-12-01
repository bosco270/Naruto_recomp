# Atualiza Windows\build\Resources\engines.json com os hashes da ISO usada no build
# (lidos de build-tools\jogo.json, gerado na extracao) e do motor recem-compilado.
$ErrorActionPreference = 'Stop'
$R = Join-Path $PSScriptRoot '..\Windows\build\Resources'
$E = 'Engines/europe-sles-55605'
function Get-Sha256($p) { (Get-FileHash -Algorithm SHA256 (Join-Path $R $p)).Hash.ToLower() }
$jogo = Get-Content -Raw -Encoding UTF8 (Join-Path $PSScriptRoot 'build-tools\jogo.json') | ConvertFrom-Json
if ($jogo.serial -ne 'SLES_556.05') { throw "ISO de outro jogo ou regiao: $($jogo.serial)" }
$perfil = [ordered]@{
  id = 'europe-sles-55605'; title = 'Ultimate Ninja 5 - Europa'
  scope = 'original-european'; videoMode = 'pal'; platform = 'windows-x64'
  isoSHA256 = $jogo.isoSHA256
  elfSHA256 = $jogo.elfSHA256
  engine = "$E/ps2run.exe"; engineSHA256 = (Get-Sha256 "$E/ps2run.exe")
  libraries = [ordered]@{ "$E/SDL2.dll" = (Get-Sha256 "$E/SDL2.dll") }
  hotKernels = $false
}
$json = [ordered]@{ schema = 1; profiles = @($perfil) } | ConvertTo-Json -Depth 5
[IO.File]::WriteAllText((Join-Path $R 'engines.json'), $json)
Write-Output "catalogo atualizado: ISO $($perfil.isoSHA256.Substring(0,12))... motor $($perfil.engineSHA256.Substring(0,12))..."
