# Divide um arquivo grande em partes de tamanho fixo (para o Claude conseguir ler).
# Uso: powershell -ExecutionPolicy Bypass -File scripts\dividir-arquivo.ps1 <arquivo> <pasta-destino> [MB por parte]
# As partes saem como <nome>.parte0, <nome>.parte1, ... e juntas (na ordem) voltam ao arquivo original.
# O arquivo de origem so e lido, nunca alterado.
param(
    [Parameter(Mandatory = $true)][string]$Arquivo,
    [Parameter(Mandatory = $true)][string]$Destino,
    [int]$MB = 300
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $Arquivo)) { throw "Arquivo nao encontrado: $Arquivo" }
New-Item -ItemType Directory -Force -Path $Destino | Out-Null
$nome = [System.IO.Path]::GetFileName($Arquivo)
$parte = [int64]$MB * 1MB
$buffer = New-Object byte[] (4MB)
$entrada = [System.IO.File]::Open($Arquivo, 'Open', 'Read', 'Read')
try {
    $total = $entrada.Length
    $i = 0
    while ($entrada.Position -lt $total) {
        $saidaNome = Join-Path $Destino ("{0}.parte{1}" -f $nome, $i)
        $saida = [System.IO.File]::Create($saidaNome)
        try {
            $falta = [Math]::Min($parte, $total - $entrada.Position)
            while ($falta -gt 0) {
                $n = $entrada.Read($buffer, 0, [int][Math]::Min($buffer.Length, $falta))
                if ($n -le 0) { throw "Leitura interrompida" }
                $saida.Write($buffer, 0, $n)
                $falta -= $n
            }
        } finally { $saida.Close() }
        Write-Host ("{0}  {1:N0} MB" -f $saidaNome, ((Get-Item -LiteralPath $saidaNome).Length / 1MB))
        $i++
    }
} finally { $entrada.Close() }
Write-Host "Pronto: $i parte(s) em $Destino"
