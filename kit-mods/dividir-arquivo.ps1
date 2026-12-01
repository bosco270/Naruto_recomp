# Divide um arquivo grande em partes de ate 300 MB (para analise de arquivos acima do
# limite de copia). Uso: dividir-arquivo.ps1 -Arquivo <caminho> -Saida <pasta>
param([Parameter(Mandatory=$true)][string]$Arquivo, [Parameter(Mandatory=$true)][string]$Saida, [long]$Tamanho = 300MB)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $Saida | Out-Null
$nome = [IO.Path]::GetFileName($Arquivo)
$entrada = [IO.File]::OpenRead($Arquivo)
$buffer = New-Object byte[] (16MB)
$parte = 0
try {
    while ($entrada.Position -lt $entrada.Length) {
        $destino = Join-Path $Saida ("{0}.parte{1}" -f $nome, $parte)
        $saidaArq = [IO.File]::Create($destino)
        $escrito = 0L
        try {
            while ($escrito -lt $Tamanho) {
                $quer = [Math]::Min($buffer.Length, $Tamanho - $escrito)
                $lido = $entrada.Read($buffer, 0, $quer)
                if ($lido -le 0) { break }
                $saidaArq.Write($buffer, 0, $lido)
                $escrito += $lido
            }
        } finally { $saidaArq.Close() }
        Write-Host ("{0}: {1:N0} bytes" -f $destino, $escrito)
        $parte++
    }
} finally { $entrada.Close() }
Write-Host "Pronto: $parte partes em $Saida"
