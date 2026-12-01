# Resume um registro de sessao grande: as mensagens que mais se repetem, o comeco e o fim.
# Uso: resumir-registro.bat [arquivo.log]  (sem arquivo: o registro mais novo da gravacao)
param([string]$Arquivo)
$ErrorActionPreference = 'Stop'
$gravacao = Join-Path $PSScriptRoot '..\gravacao'
if (-not $Arquivo) {
    $Arquivo = (Get-ChildItem (Join-Path $gravacao 'sessao-*.log') | Sort-Object LastWriteTime | Select-Object -Last 1).FullName
}
$saida = [IO.Path]::ChangeExtension($Arquivo, '.resumo.txt')
Write-Host "Resumindo $Arquivo ..."
$inicio = New-Object System.Collections.Generic.List[string]
$fim = New-Object System.Collections.Generic.Queue[string]
$marcadas = New-Object System.Collections.Generic.List[string]
$contagem = @{}
$exemplo = @{}
$linhas = 0
$leitor = New-Object IO.StreamReader($Arquivo)
try {
    while ($null -ne ($l = $leitor.ReadLine())) {
        $l = $l.Replace("`0", '')
        $linhas++
        if ($inicio.Count -lt 3000) { $inicio.Add($l) }
        if ($marcadas.Count -lt 40000 -and ($l.StartsWith('[probe]') -or $l.StartsWith('[mods]') -or $l.StartsWith('[leitura]') -or $l.StartsWith('[ee]') -or $l.StartsWith('[thread]'))) { $marcadas.Add($l) }
        $fim.Enqueue($l)
        if ($fim.Count -gt 3000) { [void]$fim.Dequeue() }
        $chave = [regex]::Replace($l, '[0-9A-Fa-f]{2,}|\d', '#')
        if ($chave.Length -gt 80) { $chave = $chave.Substring(0, 80) }
        if ($contagem.ContainsKey($chave)) { $contagem[$chave]++ } else { $contagem[$chave] = 1; $exemplo[$chave] = $l }
        if ($linhas % 1000000 -eq 0) { Write-Host "  $linhas linhas..." }
    }
} finally { $leitor.Close() }
$w = New-Object IO.StreamWriter($saida)
try {
    $w.WriteLine("registro: $Arquivo")
    $w.WriteLine("linhas: $linhas")
    $w.WriteLine('')
    $w.WriteLine('== mensagens que mais se repetem (quantidade, exemplo) ==')
    foreach ($k in ($contagem.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 60)) {
        $e = $exemplo[$k.Key]; if ($e.Length -gt 300) { $e = $e.Substring(0, 300) }
        $w.WriteLine(('{0,10}  {1}' -f $k.Value, $e))
    }
    $w.WriteLine('')
    $w.WriteLine('== sondas, mods e leituras (em ordem) ==')
    foreach ($l in $marcadas) { $w.WriteLine($l) }
    $w.WriteLine('')
    $w.WriteLine('== comeco ==')
    foreach ($l in $inicio) { $w.WriteLine($l) }
    $w.WriteLine('')
    $w.WriteLine('== fim ==')
    foreach ($l in $fim) { $w.WriteLine($l) }
} finally { $w.Close() }
Write-Host "Pronto: $saida"
