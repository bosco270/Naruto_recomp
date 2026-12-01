# Ferramenta dos personagens portados. Duas abas:
#  - "Portar da custom": abre uma custom (mod do UN5 PAL), mostra os personagens novos dela com o risco
#    de cada um, o corpo (altura x largura) e com qual personagem do UN5 ele mais se parece, e traz o
#    escolhido para uma vaga vazia (kit-mods\novo_personagem.py). Depois e rodar o construir.bat.
#  - "Habilidades": jutsus (cima + bolinha, baixo + bolinha), especial (Y + bolinha), item proprio (L2)
#    e retrato da tela de selecao de cada personagem portado, com busca nas listas.
#    Grava mods\jutsus.txt, especial-*.patch, itens.txt e selecao.txt; vale na proxima vez que o jogo abrir.
# Precisa do Python 3 (o mesmo do kit-mods).
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$Mods = Join-Path $PSScriptRoot 'mods'
$Raiz = Split-Path $PSScriptRoot -Parent
$Kit = Join-Path $Raiz 'kit-mods'
$Nomes = @{ kks = 'Kakashi classico (UN3)'; nr4 = 'Naruto (UN4)'; irk = 'Iruka (custom UN6)' }
$Modelos = @{ kkw = 'Kakashi Shippuden (70)'; nrw = 'Naruto Shippuden (57)' }
$Vagas = @(9, 21, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 44, 45)

# ---------------------------------------------------------------- arquivos
function Ler([string]$nome) {
    $p = Join-Path $Mods $nome
    if (-not (Test-Path $p)) { return @() }
    return @(Get-Content $p | Where-Object { $_ -and -not $_.StartsWith('#') })
}
function Gravar([string]$nome, [string[]]$linhas) {
    [System.IO.File]::WriteAllLines((Join-Path $Mods $nome), $linhas, [System.Text.Encoding]::ASCII)
}
function LerPersonagens {
    # personagens.txt: codigo, modelo, [numero], opcoes; "# nome: X (cod)" logo antes da linha da o nome
    $lista = @()
    $nomeAnt = $null
    $arq = Join-Path $Mods 'personagens.txt'
    $todas = if (Test-Path $arq) { @(Get-Content $arq) } else { @() }
    foreach ($l in $todas) {
        if ($l -match '^# nome: (.+) \((\w{3})\)\s*$') { $nomeAnt = @($Matches[1], $Matches[2]); continue }
        if (-not $l -or $l.StartsWith('#')) { continue }
        $p = $l.Trim() -split '\s+'
        if ($nomeAnt -and $nomeAnt[1] -eq $p[0]) { $Nomes[$p[0]] = $nomeAnt[0] }
        $nomeAnt = $null
        if ($p.Count -lt 2) { continue }
        $id = 0
        foreach ($x in $p[2..($p.Count - 1)]) { if ($x -match '^\d+$') { $id = [int]$x } }
        if ($id -eq 0 -and $p[0] -eq 'kks') { $id = 8 }
        if ($id -eq 0) { continue }
        $nome = if ($Nomes.ContainsKey($p[0])) { $Nomes[$p[0]] } else { "$($p[0]) (vaga $id)" }
        $base = if ($Modelos.ContainsKey($p[1])) { $Modelos[$p[1]] } else { $p[1] }
        $lista += [pscustomobject]@{ Nome = $nome; Cod = $p[0]; Id = $id; Base = $base }
    }
    return $lista
}
$Personagens = @(LerPersonagens)

function Python {
    # o PATH desta janela pode ser o antigo (aberta pelo Explorer antes de instalar o Python)
    $m = [Environment]::GetEnvironmentVariable('Path', 'Machine'); $u = [Environment]::GetEnvironmentVariable('Path', 'User')
    $env:Path = (@($m, $u, $env:Path) | Where-Object { $_ }) -join ';'
    foreach ($c in @('python', 'py')) {
        foreach ($cmd in @(Get-Command $c -All -ErrorAction SilentlyContinue)) {
            if ($cmd.Source -and $cmd.Source -notlike '*\WindowsApps\*') { return $cmd.Source }
        }
    }
    $lugares = @(
        (Join-Path $env:LOCALAPPDATA 'Python\pythoncore-*\python.exe'),
        (Join-Path $env:LOCALAPPDATA 'Python\bin\python.exe'),
        (Join-Path $env:LOCALAPPDATA 'Programs\Python\Python3*\python.exe'),
        'C:\Program Files\Python3*\python.exe', 'E:\Python3*\python.exe', 'E:\Python\python.exe')
    foreach ($l in $lugares) {
        $achado = Get-ChildItem $l -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
        if ($achado) { return $achado.FullName }
    }
    return $null
}
function Rodar([string[]]$argumentos, $saida) {
    # roda um script do kit-mods e vai mostrando a saida na caixa de texto
    $py = Python
    if (-not $py) { $saida.AppendText("Nao achei o Python 3 (python ou py). Instale do python.org e abra esta janela de novo.`r`n"); return 1 }
    $pi = New-Object System.Diagnostics.ProcessStartInfo
    $pi.FileName = $py
    $leaf = Split-Path $py -Leaf
    if ($leaf -like 'py*.exe' -and $leaf -notlike 'python*') { $argumentos = @('-3') + $argumentos }
    $pi.Arguments = ($argumentos | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
    $pi.UseShellExecute = $false; $pi.RedirectStandardOutput = $true; $pi.RedirectStandardError = $true
    $pi.CreateNoWindow = $true; $pi.StandardOutputEncoding = [System.Text.Encoding]::UTF8
    $pi.StandardErrorEncoding = [System.Text.Encoding]::UTF8
    $pi.EnvironmentVariables['PYTHONIOENCODING'] = 'utf-8'
    $pr = [System.Diagnostics.Process]::Start($pi)
    while (-not $pr.StandardOutput.EndOfStream) {
        $saida.AppendText($pr.StandardOutput.ReadLine() + "`r`n")
        [System.Windows.Forms.Application]::DoEvents()
    }
    $err = $pr.StandardError.ReadToEnd()
    $pr.WaitForExit()
    if ($err) { $saida.AppendText($err.Replace("`n", "`r`n")) }
    return $pr.ExitCode
}

# ---------------------------------------------------------------- listas
$Jutsus = foreach ($l in (Ler 'lista-jutsus.txt')) {
    $p = $l.Split('|')
    $marca = if ($p[3] -eq '1') { '  *' } else { '' }
    $tipo = if ([int]$p[0] % 2 -eq 0) { 'cha0' } else { 'cha1' }
    [pscustomobject]@{ Casa = [int]$p[0]; Texto = ('{0,3}  {1}  ({2}, {3}){4}' -f $p[0], $p[2], $p[1], $tipo, $marca) }
}
$Buffs = @([pscustomobject]@{ Estado = -1; Texto = 'Original do personagem (o Kakashi classico trava: o ultimate dele tem cena)' })
$Buffs += foreach ($l in (Ler 'lista-buffs.txt')) {
    $p = $l.Split('|')
    $drena = if ($p[4] -match '-') { '  [drena chakra]' } else { '' }
    [pscustomobject]@{ Estado = [int]$p[0]; Texto = ('{0,3}  buff do {1}   {2}   {3} quadros{4}' -f $p[0], $p[1], $p[2], $p[3], $drena) }
}
$Itens = @([pscustomobject]@{ Item = 0; Texto = 'O do personagem modelo' })
$Itens += foreach ($l in (Ler 'lista-itens.txt')) {
    $p = $l.Split('|')
    [pscustomobject]@{ Item = [int]$p[0]; Texto = ('{0,3}  {1}   ({2})' -f $p[0], $p[1], $p[2]) }
}

function JutsusAtuais($cod) {
    foreach ($l in (Ler 'jutsus.txt')) {
        $p = $l.Trim() -split '\s+'
        if ($p.Count -ge 3 -and $p[0] -eq $cod) { return @([int]$p[1], [int]$p[2]) }
    }
    return $null
}
function ItemAtual($cod) {
    foreach ($l in (Ler 'itens.txt')) {
        $p = $l.Trim() -split '\s+'
        if ($p.Count -ge 2 -and $p[0] -eq $cod) { return [int]$p[1] }
    }
    return 0
}
function RetratoAtual($id) {
    foreach ($l in (Ler 'selecao.txt')) {
        $p = $l.Split('|')
        if ($p[0] -eq "$id") {
            if ($p[1] -eq 'png') { return "imagem: $(Split-Path $p[2] -Leaf)" }
            return "da custom (personagem $($p[3]) dela)"
        }
    }
    return 'nenhum (aparece o Naruto classico)'
}
function EspecialAtual($cod) {
    $p = Join-Path $Mods "especial-$cod.patch"
    if (-not (Test-Path $p)) { return -1 }
    foreach ($l in (Get-Content $p)) { if ($l -match '^# estado:\s*(-?\d+)') { return [int]$Matches[1] } }
    return -1
}

# ---------------------------------------------------------------- janela
$janela = New-Object System.Windows.Forms.Form
$janela.Text = 'Personagens portados'
$janela.Size = New-Object System.Drawing.Size(1000, 700)
$janela.MinimumSize = $janela.Size
$janela.StartPosition = 'CenterScreen'
$janela.Font = New-Object System.Drawing.Font('Segoe UI', 9.5)
$abas = New-Object System.Windows.Forms.TabControl
$abas.Dock = 'Fill'
$janela.Controls.Add($abas)
$abaP = New-Object System.Windows.Forms.TabPage; $abaP.Text = '1. Portar da custom'
$abaH = New-Object System.Windows.Forms.TabPage; $abaH.Text = '2. Habilidades'
$abas.TabPages.Add($abaP); $abas.TabPages.Add($abaH)

function Ponto($x, $y) { New-Object System.Drawing.Point($x, $y) }
function Tam($w, $h) { New-Object System.Drawing.Size($w, $h) }
function Rot($pai, $texto, $x, $y, $cinza = $false) {
    $r = New-Object System.Windows.Forms.Label
    $r.Text = $texto; $r.Location = Ponto $x $y; $r.AutoSize = $true
    if ($cinza) { $r.ForeColor = 'DimGray' }
    $pai.Controls.Add($r); return $r
}
function Botao($pai, $texto, $x, $y, $w = 110) {
    $b = New-Object System.Windows.Forms.Button
    $b.Text = $texto; $b.Location = Ponto $x $y; $b.Size = Tam $w 28
    $pai.Controls.Add($b); return $b
}

# ================================================================ aba 1: portar
$Analise = $null
$AnaliseArq = $null

Rot $abaP 'ISO da custom' 12 15 | Out-Null
$tIso = New-Object System.Windows.Forms.TextBox
$tIso.Location = Ponto 110 12; $tIso.Width = 600
$isoPadrao = Get-ChildItem (Join-Path $Raiz 'dump_iso_custom') -Filter *.iso -ErrorAction SilentlyContinue | Select-Object -First 1
if ($isoPadrao) { $tIso.Text = $isoPadrao.FullName }
$abaP.Controls.Add($tIso)
$bIso = Botao $abaP 'Escolher...' 716 10 90
$bAnalisar = Botao $abaP 'Analisar' 812 10 160
$bAnalisar.Font = New-Object System.Drawing.Font('Segoe UI', 9.5, [System.Drawing.FontStyle]::Bold)

$ajuda = Rot $abaP ('Clique em Analisar: aparecem os personagens novos da custom. Comece pelos de risco BAIXO (verde). ' +
    '"Parecido com" e o personagem do UN5 com mais animacoes iguais: e o melhor modelo para ele.') 12 44 $true
$ajuda.MaximumSize = Tam 960 0

$lv = New-Object System.Windows.Forms.ListView
$lv.Location = Ponto 12 68; $lv.Size = Tam 600 300
$lv.View = 'Details'; $lv.FullRowSelect = $true; $lv.HideSelection = $false; $lv.MultiSelect = $false
foreach ($c in @(@('Num', 42), @('Cod', 42), @('Nome', 90), @('Risco', 56), @('Funcoes', 60), @('Avisos', 56), @('Corpo', 64), @('Parecido com', 170))) {
    [void]$lv.Columns.Add($c[0], $c[1])
}
$abaP.Controls.Add($lv)

# detalhes e desenho do corpo
$det = New-Object System.Windows.Forms.TextBox
$det.Location = Ponto 622 68; $det.Size = Tam 350 140
$det.Multiline = $true; $det.ReadOnly = $true; $det.ScrollBars = 'Vertical'
$det.Font = New-Object System.Drawing.Font('Consolas', 8.5)
$abaP.Controls.Add($det)
$corpo = New-Object System.Windows.Forms.PictureBox
$corpo.Location = Ponto 622 214; $corpo.Size = Tam 350 154
$corpo.BorderStyle = 'FixedSingle'; $corpo.BackColor = 'White'
$abaP.Controls.Add($corpo)

# escolhas
Rot $abaP 'Nome' 12 382 | Out-Null
$tNome = New-Object System.Windows.Forms.TextBox
$tNome.Location = Ponto 110 379; $tNome.Width = 200
$abaP.Controls.Add($tNome)
Rot $abaP 'Vaga no jogo' 330 382 | Out-Null
$cVaga = New-Object System.Windows.Forms.ComboBox
$cVaga.DropDownStyle = 'DropDownList'; $cVaga.Location = Ponto 420 379; $cVaga.Width = 70
$abaP.Controls.Add($cVaga)
Rot $abaP '(numero livre do jogo)' 496 382 $true | Out-Null

Rot $abaP 'Modelo' 12 416 | Out-Null
$cModelo = New-Object System.Windows.Forms.ComboBox
$cModelo.DropDownStyle = 'DropDownList'; $cModelo.Location = Ponto 110 413; $cModelo.Width = 380; $cModelo.MaxDropDownItems = 25
$abaP.Controls.Add($cModelo)
$lModelo = Rot $abaP 'personagem do UN5 em que ele se apoia (arquivos, som e Y + bolinha de reserva)' 496 416 $true

$cbRetrato = New-Object System.Windows.Forms.CheckBox
$cbRetrato.Text = 'Trazer o retrato da selecao da custom'; $cbRetrato.Checked = $true
$cbRetrato.Location = Ponto 110 446; $cbRetrato.AutoSize = $true
$abaP.Controls.Add($cbRetrato)
$bPortar = Botao $abaP 'Portar' 812 442 160
$bPortar.Font = New-Object System.Drawing.Font('Segoe UI', 9.5, [System.Drawing.FontStyle]::Bold)
$bPortar.Enabled = $false

$saida = New-Object System.Windows.Forms.TextBox
$saida.Multiline = $true; $saida.ScrollBars = 'Vertical'; $saida.ReadOnly = $true
$saida.Font = New-Object System.Drawing.Font('Consolas', 8.5)
$saida.Location = Ponto 12 478; $saida.Size = Tam 960 170
$abaP.Controls.Add($saida)

$ModelosUn5 = @()
function EncherVagas {
    $cVaga.Items.Clear()
    $usadas = @($Personagens | ForEach-Object { $_.Id })
    foreach ($v in $Vagas) { if ($usadas -notcontains $v) { [void]$cVaga.Items.Add("$v") } }
    if ($cVaga.Items.Count) { $cVaga.SelectedIndex = 0 }
}
EncherVagas

function CorRisco($r) {
    switch ($r) { 'baixo' { return [System.Drawing.Color]::FromArgb(220, 245, 220) }
                  'medio' { return [System.Drawing.Color]::FromArgb(255, 240, 200) }
                  default { return [System.Drawing.Color]::FromArgb(255, 220, 220) } }
}
function CarregarAnalise($arq) {
    $script:Analise = Get-Content $arq -Raw -Encoding UTF8 | ConvertFrom-Json
    $script:AnaliseArq = $arq
    $lv.Items.Clear()
    foreach ($a in $Analise.custom) {
        $it = New-Object System.Windows.Forms.ListViewItem("$($a.id)")
        [void]$it.SubItems.Add($a.codigo)
        if ($a.erro) {
            [void]$it.SubItems.Add('?'); [void]$it.SubItems.Add('erro'); $it.BackColor = CorRisco 'alto'
        } else {
            $nome = $a.nome; if ($a.portado) { $nome = "$nome (ja portado)" }
            [void]$it.SubItems.Add($nome)
            [void]$it.SubItems.Add($a.risco.ToUpper())
            [void]$it.SubItems.Add("$($a.funcoes)")
            [void]$it.SubItems.Add("$($a.fora + $a.jogo_diferente + $a.btl)")
            [void]$it.SubItems.Add(('{0}x{1}' -f [int]$a.corpo[0], [int]$a.corpo[1]))
            $par = $a.parecidos | Select-Object -First 1
            if ($par) { [void]$it.SubItems.Add(('{0} ({1}%)' -f $par.nome, $par.animacoes_iguais)) } else { [void]$it.SubItems.Add('-') }
            $it.BackColor = CorRisco $a.risco
            if ($a.portado) { $it.ForeColor = 'Gray' }
        }
        $it.Tag = $a
        [void]$lv.Items.Add($it)
    }
    $script:ModelosUn5 = @($Analise.un5 | Sort-Object { $_.id })
    $cModelo.Items.Clear()
    foreach ($m in $ModelosUn5) { [void]$cModelo.Items.Add(('{0,2}  {1}   corpo {2}x{3}' -f $m.id, $m.nome, [int]$m.corpo[0], [int]$m.corpo[1])) }
}
# a ultima analise desta ISO, se ja tiver
function ArqAnalise {
    $n = [System.IO.Path]::GetFileNameWithoutExtension($tIso.Text) -replace '[^A-Za-z0-9_.-]+', '_'
    return Join-Path $Kit "extraido\analise-$n.json"
}
if ($tIso.Text -and (Test-Path (ArqAnalise))) { CarregarAnalise (ArqAnalise) }

function Selecionado {
    if ($lv.SelectedItems.Count -eq 0) { return $null }
    return $lv.SelectedItems[0].Tag
}
function ModeloEscolhido {
    if ($cModelo.SelectedIndex -lt 0) { return $null }
    return $ModelosUn5[$cModelo.SelectedIndex]
}

# desenho: as duas caixas do corpo (altura x largura) lado a lado e uma por cima da outra
$corpo.Add_Paint({
    param($s, $e)
    $g = $e.Graphics
    $g.SmoothingMode = 'AntiAlias'
    $a = Selecionado; $m = ModeloEscolhido
    $fonte = New-Object System.Drawing.Font('Segoe UI', 8)
    if (-not $a -or $a.erro) { $g.DrawString('Escolha um personagem na lista.', $fonte, [System.Drawing.Brushes]::Gray, 8, 8); return }
    $H = $corpo.Height - 34; $chao = $corpo.Height - 20
    $alturas = @([double]$a.corpo[0]); if ($m) { $alturas += [double]$m.corpo[0] }
    $esc = $H / (($alturas | Measure-Object -Maximum).Maximum)
    $azul = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(150, 70, 130, 220))
    $cinza = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(150, 160, 160, 160))
    $tracejado = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(200, 90, 90, 90), 1.5)
    $tracejado.DashStyle = 'Dash'
    $g.DrawLine([System.Drawing.Pens]::Silver, 6, $chao, $corpo.Width - 6, $chao)
    function Caixa($cx, $alt, $larg, $pincel, $rotulo) {
        $w = $larg * $esc; $h = $alt * $esc
        $g.FillRectangle($pincel, [float]($cx - $w / 2), [float]($chao - $h), [float]$w, [float]$h)
        $g.DrawString($rotulo, $fonte, [System.Drawing.Brushes]::Black, [float]($cx - $w / 2), [float]($chao + 2))
    }
    Caixa 70 $a.corpo[0] $a.corpo[1] $azul ('{0} {1}x{2}' -f $a.codigo, [int]$a.corpo[0], [int]$a.corpo[1])
    if ($m) {
        Caixa 190 $m.corpo[0] $m.corpo[1] $cinza ('{0} {1}x{2}' -f $m.codigo, [int]$m.corpo[0], [int]$m.corpo[1])
        # comparacao: as duas no mesmo lugar
        $cx = 295
        $w1 = $a.corpo[1] * $esc; $h1 = $a.corpo[0] * $esc; $w2 = $m.corpo[1] * $esc; $h2 = $m.corpo[0] * $esc
        $g.FillRectangle($azul, [float]($cx - $w1 / 2), [float]($chao - $h1), [float]$w1, [float]$h1)
        $g.DrawRectangle($tracejado, [float]($cx - $w2 / 2), [float]($chao - $h2), [float]$w2, [float]$h2)
        $g.DrawString('juntos', $fonte, [System.Drawing.Brushes]::Black, [float]($cx - 18), [float]($chao + 2))
        $dh = [int]$a.corpo[0] - [int]$m.corpo[0]; $dw = [int]$a.corpo[1] - [int]$m.corpo[1]
        $txt = if ([math]::Abs($dh) -le 10 -and [math]::Abs($dw) -le 10) { 'corpo parecido com o modelo' } else { ('diferenca: altura {0:+0;-0;0}, largura {1:+0;-0;0}' -f $dh, $dw) }
        $g.DrawString($txt, $fonte, [System.Drawing.Brushes]::DimGray, 6, 4)
    }
})

function MostrarDetalhes {
    $a = Selecionado
    if (-not $a) { return }
    if ($a.erro) { $det.Text = "Nao deu para analisar o $($a.id): $($a.erro)"; $bPortar.Enabled = $false; $corpo.Invalidate(); return }
    $L = @()
    $L += "$($a.nome)  (numero $($a.id) na custom, codigo $($a.codigo))"
    if ($a.portado) { $L += "JA PORTADO na vaga $($a.portado)." }
    $L += "Risco $($a.risco.ToUpper()): $($a.funcoes) funcoes proprias, ficha de $([int]($a.ficha / 1024)) KB"
    $L += "  $($a.fora) ponteiro(s) para coisas que nao vem junto"
    $L += "  $($a.jogo_diferente) funcao(oes) do jogo mudada(s) pela custom"
    $L += "  $($a.btl) chamada(s) ao modulo de batalha para conferir"
    $L += "$($a.comandos) comandos, $($a.golpes) golpes, $($a.animacoes) animacoes"
    $arqs = @(); foreach ($k in @('1bod1', '2bod1', '3eye', '3pct')) { if ($a.arquivos.$k) { $arqs += $k } else { $arqs += "$k(falta)" } }
    $L += 'Arquivos: ' + ($arqs -join ' ')
    $L += 'Parecido com (animacoes iguais):'
    foreach ($p in $a.parecidos) { $L += ('  {0,2} {1} {2}%' -f $p.id, $p.nome, $p.animacoes_iguais) }
    $L += 'Corpo mais parecido:'
    foreach ($p in $a.corpo_parecido) { $L += ('  {0,2} {1} {2}x{3}' -f $p.id, $p.nome, [int]$p.corpo[0], [int]$p.corpo[1]) }
    $det.Text = $L -join "`r`n"
    $nome = $a.nome.TrimEnd('?')
    $tNome.Text = $nome
    # modelo: o mais parecido nas animacoes (se for bem parecido), senao o Kakashi Shippuden
    $alvo = 70
    $par = $a.parecidos | Select-Object -First 1
    if ($par -and $par.animacoes_iguais -ge 60) { $alvo = $par.id }
    for ($i = 0; $i -lt $ModelosUn5.Count; $i++) { if ($ModelosUn5[$i].id -eq $alvo) { $cModelo.SelectedIndex = $i } }
    $bPortar.Enabled = -not $a.portado
    $corpo.Invalidate()
}
$lv.Add_SelectedIndexChanged({ MostrarDetalhes })
$cModelo.Add_SelectedIndexChanged({ $corpo.Invalidate() })

$bIso.Add_Click({
    $d = New-Object System.Windows.Forms.OpenFileDialog; $d.Filter = 'ISO|*.iso'
    if ($d.ShowDialog() -eq 'OK') {
        $tIso.Text = $d.FileName
        if (Test-Path (ArqAnalise)) { CarregarAnalise (ArqAnalise) } else { $lv.Items.Clear() }
    }
})
$bAnalisar.Add_Click({
    if (-not (Test-Path $tIso.Text)) { $saida.AppendText("Escolha a ISO da custom.`r`n"); return }
    $saida.Clear()
    $bAnalisar.Enabled = $false
    $rc = Rodar @((Join-Path $Kit 'analisar_custom.py'), $tIso.Text) $saida
    $bAnalisar.Enabled = $true
    if ($rc -eq 0 -and (Test-Path (ArqAnalise))) { CarregarAnalise (ArqAnalise) }
})
$bPortar.Add_Click({
    $a = Selecionado; $m = ModeloEscolhido
    if (-not $a -or -not $m) { return }
    if ($cVaga.SelectedIndex -lt 0) { $saida.AppendText("Nao sobrou vaga vazia.`r`n"); return }
    if ($a.risco -eq 'alto') {
        $r = [System.Windows.Forms.MessageBox]::Show(
            "O $($a.nome) e de risco ALTO: tem coisas que a custom faz por conta propria e que talvez nao venham junto. Pode travar ao entrar na luta.`r`n`r`nPortar assim mesmo?",
            'Risco alto', 'YesNo', 'Warning')
        if ($r -ne 'Yes') { return }
    }
    $nome = if ($tNome.Text) { $tNome.Text } else { $a.codigo }
    $args2 = @((Join-Path $Kit 'novo_personagem.py'), '--custom', $tIso.Text, '--id', "$($a.id)",
               '--novo-id', "$($cVaga.SelectedItem)", '--codigo', $a.codigo, '--nome', $nome, '--modelo', "$($m.id)")
    if (-not $cbRetrato.Checked) { $args2 += '--sem-retrato-selecao' }
    $saida.Clear()
    $bPortar.Enabled = $false
    $rc = Rodar $args2 $saida
    if ($rc -eq 0) {
        $Nomes[$a.codigo] = $nome
        $script:Personagens = @(LerPersonagens)
        EncherPersonagens
        EncherVagas
        $saida.AppendText("`r`nPronto. Agora rode o construir.bat. Jutsus, especial e item: aba 2. Habilidades.`r`n")
        # marca na lista como portado (a proxima analise ja ve pelo personagens.txt)
        $it = $lv.SelectedItems[0]
        $it.SubItems[2].Text = "$($it.SubItems[2].Text) (ja portado)"; $it.ForeColor = 'Gray'
        $a.portado = 'sim'
    } else { $bPortar.Enabled = $true }
})

# ================================================================ aba 2: habilidades
Rot $abaH 'Personagem' 16 20 | Out-Null
$cPers = New-Object System.Windows.Forms.ComboBox
$cPers.DropDownStyle = 'DropDownList'; $cPers.Location = Ponto 190 16; $cPers.Width = 300
$abaH.Controls.Add($cPers)
$lBase = Rot $abaH '' 500 20 $true

Rot $abaH 'Buscar nas listas' 16 58 | Out-Null
$tBusca = New-Object System.Windows.Forms.TextBox
$tBusca.Location = Ponto 190 55; $tBusca.Width = 300
$abaH.Controls.Add($tBusca)
Rot $abaH 'nome ou codigo de 3 letras (ex.: kkw, rasengan, chidori)' 500 58 $true | Out-Null

function Lista($y) {
    $c = New-Object System.Windows.Forms.ComboBox
    $c.DropDownStyle = 'DropDownList'; $c.Location = Ponto 190 $y; $c.Width = 770; $c.MaxDropDownItems = 25
    $abaH.Controls.Add($c); return $c
}
Rot $abaH 'Cima + bolinha' 16 104 | Out-Null
$cCima = Lista 100
Rot $abaH 'Baixo + bolinha' 16 144 | Out-Null
$cBaixo = Lista 140
Rot $abaH 'Especial (Y + bolinha)' 16 184 | Out-Null
$cEsp = Lista 180
Rot $abaH 'Item proprio (L2)' 16 224 | Out-Null
$cItem = Lista 220
Rot $abaH 'Retrato da selecao' 16 264 | Out-Null
$lRetrato = Rot $abaH '' 190 264 $true
$bRetrato = Botao $abaH 'Trocar (PNG)...' 800 258 160

$aviso = New-Object System.Windows.Forms.Label
$aviso.Location = Ponto 16 304; $aviso.Size = Tam 950 130
$aviso.ForeColor = 'DimGray'
$aviso.Text = "cha0 = numero PAR, cha1 = numero IMPAR.  * = jutsu que o proprio jogo deixa trocar no Customize Jutsu.`r`n" +
    "Cima + bolinha precisa ser cha0 (PAR): dele saem as animacoes do Y + bolinha e do comeco desse jutsu. Baixo + bolinha pode ser qualquer um.`r`n" +
    "Os jutsus daqui sao o padrao: se voce escolher outros na tela Customize Jutsu do jogo, vale a escolha da tela.`r`n" +
    "Buff: os personagens portados usam os mesmos 3 registros de ultimate (os do personagem 88), entao vale o ultimo salvo.`r`n" +
    "Item: o primeiro do L2, infinito. Item especial de outro personagem pode travar (o 22 precisa dos arquivos do Guy).`r`n" +
    "Retrato: imagem PNG de 168x168 com fundo transparente (outro tamanho e ajustado)."
$abaH.Controls.Add($aviso)

$bSalvar = Botao $abaH 'Salvar' 750 444 100
$bFechar = Botao $abaH 'Fechar' 860 444 100
$bFechar.Add_Click({ $janela.Close() })
$status = Rot $abaH '' 16 450
$status.ForeColor = 'ForestGreen'

# listas com busca: cada caixa guarda os itens que aparecem (o filtro so esconde; o escolhido fica)
$Mostrados = @{}
function Encher($combo, $lista, $chave, $valor) {
    $f = $tBusca.Text.Trim()
    $combo.Items.Clear()
    $aparecem = @()
    foreach ($i in $lista) {
        if (-not $f -or $i.Texto -like "*$f*" -or $i.$chave -eq $valor) { $aparecem += $i; [void]$combo.Items.Add($i.Texto) }
    }
    $Mostrados[$combo.GetHashCode()] = $aparecem
    for ($k = 0; $k -lt $aparecem.Count; $k++) { if ($aparecem[$k].$chave -eq $valor) { $combo.SelectedIndex = $k } }
}
function Valor($combo, $chave, $padrao) {
    $aparecem = $Mostrados[$combo.GetHashCode()]
    if ($combo.SelectedIndex -lt 0 -or -not $aparecem) { return $padrao }
    return $aparecem[$combo.SelectedIndex].$chave
}
function EncherTudo($cima, $baixo, $est, $item) {
    Encher $cCima $Jutsus 'Casa' $cima
    Encher $cBaixo $Jutsus 'Casa' $baixo
    Encher $cEsp $Buffs 'Estado' $est
    Encher $cItem $Itens 'Item' $item
}
$tBusca.Add_TextChanged({
    EncherTudo (Valor $cCima 'Casa' -1) (Valor $cBaixo 'Casa' -1) (Valor $cEsp 'Estado' -1) (Valor $cItem 'Item' 0)
})

function EncherPersonagens {
    $cPers.Items.Clear()
    foreach ($p in $Personagens) { [void]$cPers.Items.Add($p.Nome) }
    if ($cPers.Items.Count) { $cPers.SelectedIndex = $cPers.Items.Count - 1 }
}
function Carregar {
    if ($cPers.SelectedIndex -lt 0) { return }
    $p = $Personagens[$cPers.SelectedIndex]
    $lBase.Text = "vaga $($p.Id), feito sobre o $($p.Base)"
    $j = JutsusAtuais $p.Cod
    if (-not $j) { $j = @((2 * $p.Id), (2 * $p.Id + 1)) }
    $tBusca.Text = ''
    EncherTudo $j[0] $j[1] (EspecialAtual $p.Cod) (ItemAtual $p.Cod)
    if ($cEsp.SelectedIndex -lt 0) { $cEsp.SelectedIndex = 0 }
    if ($cItem.SelectedIndex -lt 0) { $cItem.SelectedIndex = 0 }
    $lRetrato.Text = RetratoAtual $p.Id
    $status.Text = ''
}
$cPers.Add_SelectedIndexChanged({ Carregar })

$bSalvar.Add_Click({
    if ($cPers.SelectedIndex -lt 0) { return }
    $p = $Personagens[$cPers.SelectedIndex]
    $cima = Valor $cCima 'Casa' -1; $baixo = Valor $cBaixo 'Casa' -1
    if ($cima -lt 0 -or $baixo -lt 0) { $status.ForeColor = 'Firebrick'; $status.Text = 'Escolha os dois jutsus (limpe a busca se a lista estiver vazia).'; return }
    if ($cima % 2 -ne 0) {
        $r = [System.Windows.Forms.MessageBox]::Show(
            "O jutsu de cima + bolinha ($cima) e cha1 (numero impar). Sem um cha0 (numero par) no primeiro jutsu, o Y + bolinha fica sem animacao (o personagem trava parado).`r`n`r`nSalvar assim mesmo?",
            'Jutsu 1 impar', 'YesNo', 'Warning')
        if ($r -ne 'Yes') { return }
    }

    # jutsus.txt
    $p0 = Join-Path $Mods 'jutsus.txt'
    $todas = if (Test-Path $p0) { @(Get-Content $p0) } else { @('# Jutsus de um personagem novo: codigo, jutsu 1 (cima + bolinha), jutsu 2 (baixo + bolinha).') }
    $novas = @(); $achou = $false
    foreach ($l in $todas) {
        if (-not $l.StartsWith('#') -and ($l.Trim() -split '\s+')[0] -eq $p.Cod) { $novas += "$($p.Cod) $cima $baixo"; $achou = $true }
        else { $novas += $l }
    }
    if (-not $achou) { $novas += "$($p.Cod) $cima $baixo" }
    Gravar 'jutsus.txt' $novas

    # especial
    $est = Valor $cEsp 'Estado' -1
    $id = $p.Id
    $l = @("# Especial (Y + bolinha) do $($p.Nome), gravado pela ferramenta habilidades.ps1.", "# estado: $est")
    if ($est -ge 0) {
        $h = { param($a, $n, $v) "0 {0:x8} {1} {2}" -f $a, $n, $v; "1 {0:x8} {1} {2}" -f $a, $n, $v }
        $l += '# lista de ultimates (0x5B7460): a do personagem 88, tres "Chakra Release" sem cena'
        $l += & $h (0x5B7460 + 4 * $id) 4 '006118e8'
        $l += '# ultimate padrao (0x5B75E0, 2 bytes): o registro 203'
        $l += & $h (0x5B75E0 + 2 * $id) 2 '00cb'
        $l += '# o bit 0x40 que liga o Chakra Release (0x5C8FD0, terceiro byte)'
        $l += & $h (0x5C8FD2 + 4 * $id) 1 '40'
        $l += '# estado aceito para soltar o chakra (0x5C91B0: valor e quantidade 1)'
        $l += & $h (0x5C91B0 + 8 * $id) 4 ('{0:x8}' -f $est)
        $l += & $h (0x5C91B4 + 8 * $id) 4 '00000001'
        $r = @('# Os 3 registros de ultimate do personagem 88 (203, 204, 205; tabela carregada do disco em 0x920610,',
               '# so a cada quadro): o buff que eles dao. Gravado pela ferramenta habilidades.ps1.',
               "# estado: $est")
        foreach ($a in 0x9215FA, 0x92160E, 0x921622) { $r += '1 {0:x8} 2 {1:x4}' -f $a, $est }
        Gravar 'especial-registros.patch' $r
    }
    Gravar "especial-$($p.Cod).patch" $l

    # itens.txt
    $item = Valor $cItem 'Item' 0
    $p1 = Join-Path $Mods 'itens.txt'
    $todas = if (Test-Path $p1) { @(Get-Content $p1) } else { @('# Item proprio de arremesso (L2 na luta, infinito) de um personagem novo: codigo e item (mods\lista-itens.txt).') }
    $novas = @(); $achou = $false
    foreach ($x in $todas) {
        if (-not $x.StartsWith('#') -and ($x.Trim() -split '\s+')[0] -eq $p.Cod) {
            if ($item -gt 0) { $novas += "$($p.Cod) $item" }; $achou = $true
        } else { $novas += $x }
    }
    if (-not $achou -and $item -gt 0) { $novas += "$($p.Cod) $item" }
    Gravar 'itens.txt' $novas
    $status.ForeColor = 'ForestGreen'; $status.Text = 'Salvo. Vale na proxima vez que o jogo abrir.'
})

$bRetrato.Add_Click({
    if ($cPers.SelectedIndex -lt 0) { return }
    $p = $Personagens[$cPers.SelectedIndex]
    $dlg = New-Object System.Windows.Forms.OpenFileDialog
    $dlg.Filter = 'Imagem PNG (168x168, com transparencia)|*.png'
    if ($dlg.ShowDialog() -ne 'OK') { return }
    $linhas = @(Get-Content (Join-Path $Mods 'selecao.txt') -ErrorAction SilentlyContinue)
    if (-not $linhas) { $linhas = @('# Retratos da tela de selecao: numero|custom|ISO|numero na custom  ou  numero|png|arquivo') }
    $novas = @($linhas | Where-Object { $_.StartsWith('#') -or $_.Split('|')[0] -ne "$($p.Id)" })
    $novas += "$($p.Id)|png|$($dlg.FileName)"
    Gravar 'selecao.txt' $novas
    $status.ForeColor = 'DimGray'; $status.Text = 'Refazendo o charsel1.ccs...'
    $caixa = New-Object System.Windows.Forms.TextBox
    $rc = Rodar @((Join-Path $Kit 'novo_personagem.py'), '--so-selecao') $caixa
    if ($rc -eq 0) { $status.ForeColor = 'ForestGreen'; $status.Text = 'Retrato trocado. Vale na proxima vez que o jogo abrir.' }
    else { $status.ForeColor = 'Firebrick'; $status.Text = 'Nao deu: ' + ($caixa.Text -split "`r`n" | Where-Object { $_ } | Select-Object -Last 1) }
    $lRetrato.Text = RetratoAtual $p.Id
})

EncherPersonagens
[void]$janela.ShowDialog()
