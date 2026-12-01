# Repassa a saida do construir.bat para a janela e para o log ao mesmo tempo.
param([string]$Log)
$enc = New-Object System.Text.UTF8Encoding($false)
$w = New-Object System.IO.StreamWriter($Log, $false, $enc)
$w.AutoFlush = $true
$in = [Console]::In
while ($null -ne ($l = $in.ReadLine())) {
    [Console]::Out.WriteLine($l)
    $w.WriteLine($l)
}
$w.Close()
