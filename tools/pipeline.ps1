# pipeline.ps1 — tubería completa del recomp de Killer Instinct.
#
#   .\tools\pipeline.ps1 verify      verifica tus volcados contra los CRC de MAME
#   .\tools\pipeline.ps1 build       configura y compila (ki_tool, ki_recomp, ki1)
#   .\tools\pipeline.ps1 capture     juega con el intérprete y registra funciones (sal con Esc)
#   .\tools\pipeline.ps1 recompile   genera C++ desde capture/ y recompila el juego
#   .\tools\pipeline.ps1 play        juega (código recompilado + intérprete de respaldo)
#   .\tools\pipeline.ps1 smoke       prueba sin manos: 1vs1 por guion, compara contra el intérprete
#   .\tools\pipeline.ps1 net         prueba del online: rollback forzado y dos procesos por UDP
#   .\tools\pipeline.ps1 import      importa los volcados a build\testdata y corre ki_tests (zip, CHD, biblioteca)
#   .\tools\pipeline.ps1 ui          capturas del launcher y del F10 a saves\ui, y dos partidas seguidas en un proceso
#   .\tools\pipeline.ps1 pgo         regenera pgo\ki1.profdata (perfil del intérprete para el exe oficial)
#   .\tools\pipeline.ps1 all         build + import + verify + capture + recompile
param([Parameter(Position = 0)][string]$Step = "all")

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Dumps = Join-Path (Split-Path -Parent $Root) "killer instinct"
$MameDumps = Join-Path (Split-Path -Parent $Root) "cd"      # set de MAME (kinst.zip + kinst-chd.zip), opcional
$Toolchain = Join-Path $env:USERPROFILE ".local\share\retcomm\toolchains\cmake-clang-v1\latest"

function Use-Toolchain {
    if (Test-Path "$Toolchain\bin\cmake.exe") {
        $env:PATH = "$Toolchain\bin;$env:PATH"
        $env:CC = "$Toolchain\bin\clang.exe"
        $env:CXX = "$Toolchain\bin\clang++.exe"
        $env:SDL3_DIR = "$Toolchain\deps\lib\cmake\SDL3"
    }
}

function Invoke-Checked([string]$Exe, [string[]]$ArgList) {
    # Los programas escriben su registro en stderr: que eso no cuente como error en PowerShell 5.1
    $prev = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    try { & $Exe @ArgList 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $prev }
    if ($LASTEXITCODE -ne 0) { throw "$Exe falló con código $LASTEXITCODE" }
}

function Step-Verify { Invoke-Checked "$Root\build\ki_tool.exe" @("verify", $Dumps) }

function Step-Build {
    Use-Toolchain
    if (-not (Test-Path "$Root\game.ini")) { Copy-Item "$Root\config\game.example.ini" "$Root\game.ini" }
    Invoke-Checked "cmake" @("-S", $Root, "-B", "$Root\build", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release")
    Invoke-Checked "cmake" @("--build", "$Root\build")
}

function Step-Capture {
    Write-Host "Juega un rato con el intérprete (varios personajes, escenarios, combos, finishers)."
    Write-Host "Cada sesión SUMA funciones a capture\entries.txt. Sal con Esc."
    Push-Location $Root
    try { Invoke-Checked "$Root\build\ki1.exe" @("--interp", "--capture") } finally { Pop-Location }
}

function Step-Recompile {
    Use-Toolchain
    Push-Location $Root
    try {
        $rargs = @("--capture", "capture", "--out", "generated")
        if (Test-Path "$Root\config\entries_extra.txt") { $rargs += @("--extra", "config\entries_extra.txt") }
        Invoke-Checked "$Root\build\ki_recomp.exe" $rargs
        Get-Content "$Root\generated\ki1_rec_report.txt"
        Invoke-Checked "cmake" @("-S", $Root, "-B", "$Root\build")
        Invoke-Checked "cmake" @("--build", "$Root\build")
    } finally { Pop-Location }
}

function Step-Play {
    Push-Location $Root
    try { & "$Root\build\ki1.exe" } finally { Pop-Location }
}

function Step-Smoke {
    Push-Location $Root
    try {
        New-Item -ItemType Directory -Force "$Root\saves" | Out-Null
        Invoke-Checked "$Root\build\ki1.exe" @("--headless", "--input-script", "tests\vs_smoke.txt", "--frames", "2750", "--screenshot", "2750", "saves\smoke_rec.png", "--wav", "saves\smoke_rec.wav")
        Invoke-Checked "$Root\build\ki1.exe" @("--headless", "--input-script", "tests\vs_smoke.txt", "--frames", "2750", "--screenshot", "2750", "saves\smoke_rec2.png", "--wav", "saves\smoke_rec2.wav")
        $a = (Get-FileHash "$Root\saves\smoke_rec.png").Hash
        $b = (Get-FileHash "$Root\saves\smoke_rec2.png").Hash
        $wa = (Get-FileHash "$Root\saves\smoke_rec.wav").Hash
        $wb = (Get-FileHash "$Root\saves\smoke_rec2.wav").Hash
        if ((Get-Item "$Root\saves\smoke_rec.wav").Length -lt 100000) { throw "La placa de sonido no generó audio (¿faltan las ROMs U10-U36?)" }
        if ($a -eq $b -and $wa -eq $wb) { Write-Host "OK: determinista (imagen y audio idénticos en dos corridas). Imagen: saves\smoke_rec.png, audio: saves\smoke_rec.wav" }
        else { throw "NO determinista: las dos corridas difieren" }
    } finally { Pop-Location }
}


function Step-Import {
    # Importa tus volcados (placa y, si está, el set de MAME en ..\cd) a build\testdata y corre ki_tests.
    $data = "$Root\build\testdata"
    Invoke-Checked "$Root\build\ki_tool.exe" @("import", $Dumps, "--data", "$data\placa")
    $env:KI_TEST_DUMPS = $Dumps
    if (Test-Path $MameDumps) {
        Invoke-Checked "$Root\build\ki_tool.exe" @("import", $MameDumps, "--data", "$data\mame")
        $env:KI_TEST_CD = $MameDumps
    } else { Write-Host "(sin set de MAME en ${MameDumps}: se saltan sus pruebas)" }
    Invoke-Checked "$Root\build\ki_tests.exe" @()
}

function Step-Ui {
    # Capturas de cada pantalla del launcher (sin datos y con la carpeta de placa), del menú F10 a dos
    # tamaños de ventana, ida y vuelta launcher -> juego -> launcher, y dos partidas en un mismo proceso.
    $out = "$Root\saves\ui"
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    New-Item -ItemType Directory -Force $out | Out-Null
    $placa = "$Root\build\testdata\placa"
    if (-not (Test-Path "$placa\library.json")) { throw "Falta ${placa}: corre antes .\tools\pipeline.ps1 import" }
    $ok = "$out\datos"
    Copy-Item -Recurse $placa $ok
    $env:KI_LAUNCHER_SHOT = "$out\vacio"; Invoke-Checked "$Root\build\ki1.exe" @("--launcher", "--data", "$out\sin_datos")
    $env:KI_LAUNCHER_SHOT = "$out\launcher"; $env:KI_LAUNCHER_AUTOPLAY = "2"; $env:KI_GAME_FRAMES = "600"
    Invoke-Checked "$Root\build\ki1.exe" @("--launcher", "--data", $ok)
    Remove-Item Env:KI_LAUNCHER_SHOT, Env:KI_LAUNCHER_AUTOPLAY, Env:KI_GAME_FRAMES
    $env:KI_MENU_SHOT = "300:$out\f10"; Invoke-Checked "$Root\build\ki1.exe" @("--data", $ok, "--frames", "310")
    $env:KI_MENU_SHOT = "300:$out\f10_grande"; $env:KI_MENU_SHOT_SIZE = "1600x900"
    Invoke-Checked "$Root\build\ki1.exe" @("--data", $ok, "--frames", "310")
    Remove-Item Env:KI_MENU_SHOT, Env:KI_MENU_SHOT_SIZE
    # en inglés
    $env:KI_LANG = "en"
    $env:KI_LAUNCHER_SHOT = "$out\en_vacio"; Invoke-Checked "$Root\build\ki1.exe" @("--launcher", "--data", "$out\sin_datos_en")
    $env:KI_LAUNCHER_SHOT = "$out\en_launcher"; Invoke-Checked "$Root\build\ki1.exe" @("--launcher", "--data", $ok)
    Remove-Item Env:KI_LAUNCHER_SHOT
    $env:KI_MENU_SHOT = "300:$out\en_f10"; Invoke-Checked "$Root\build\ki1.exe" @("--data", $ok, "--frames", "310")
    Remove-Item Env:KI_MENU_SHOT, Env:KI_LANG
    Push-Location $Root
    try {
        Invoke-Checked "$Root\build\ki1.exe" @("--headless", "--sessions", "2", "--input-script", "tests\vs_smoke.txt", "--frames", "2750", "--screenshot", "2750", "$out\sesion.png")
    } finally { Pop-Location }
    $a = (Get-FileHash "$out\sesion_0.png").Hash; $b = (Get-FileHash "$out\sesion_1.png").Hash
    if ($a -ne $b) { throw "Dos partidas en el mismo proceso dieron imágenes distintas" }
    $n = (Get-ChildItem "$out\*.png").Count
    Write-Host "OK: $n capturas en $out; dos partidas seguidas en un proceso, idénticas"
}

function Step-Net {
    Push-Location $Root
    try {
        New-Item -ItemType Directory -Force "$Root\saves" | Out-Null
        $common = @("--headless", "--input-script", "tests\vs_smoke.txt", "--frames", "2750", "--screenshot", "2700")
        Invoke-Checked "$Root\build\ki1.exe" (@("--rollback-test", "0") + $common + @("saves\net_rb0.png"))
        Invoke-Checked "$Root\build\ki1.exe" (@("--rollback-test", "6") + $common + @("saves\net_rb6.png"))
        if ((Get-FileHash "$Root\saves\net_rb0.png").Hash -ne (Get-FileHash "$Root\saves\net_rb6.png").Hash) { throw "El rollback cambia el resultado" }
        Write-Host "OK: rollback forzado (6 frames cada 7) idéntico a sin rollback"
        # dos procesos por UDP en esta máquina, con latencia y pérdida artificiales en el invitado
        $hostArgs = @("--host", "7849") + $common + @("saves\net_host.png")
        $h = Start-Process -FilePath "$Root\build\ki1.exe" -ArgumentList $hostArgs -NoNewWindow -PassThru -RedirectStandardError "$Root\saves\net_host.log"
        Start-Sleep -Milliseconds 500
        Invoke-Checked "$Root\build\ki1.exe" (@("--join", "127.0.0.1:7849", "--net-lag", "50", "--net-loss", "5") + $common + @("saves\net_guest.png"))
        $h | Wait-Process -Timeout 60
        if ((Get-FileHash "$Root\saves\net_host.png").Hash -ne (Get-FileHash "$Root\saves\net_guest.png").Hash) { throw "Anfitrión e invitado terminaron distintos" }
        if ((Get-FileHash "$Root\saves\net_host.png").Hash -ne (Get-FileHash "$Root\saves\net_rb0.png").Hash) { throw "La partida en red difiere de la local" }
        if (Select-String -Path "$Root\saves\net_host.log" -Pattern "DESINCRON" -Quiet) { throw "Desincronización detectada" }
        Write-Host "OK: anfitrión e invitado por UDP (50 ms, 5 % de pérdida) idénticos a la partida local"
        # discos distintos (placa real y MAME, ver 'pipeline.ps1 import'): el anfitrión impone su zona de operador
        $placa = "$Root\build\testdata\placa"; $mame = "$Root\build\testdata\mame"
        if ((Test-Path "$placa\library.json") -and (Test-Path "$mame\library.json")) {
            $hostArgs = @("--data", "`"$placa`"", "--host", "7850") + $common + @("saves\net_mix_host.png")   # Start-Process no cita rutas con espacios
            $h = Start-Process -FilePath "$Root\build\ki1.exe" -ArgumentList $hostArgs -NoNewWindow -PassThru -RedirectStandardError "$Root\saves\net_mix_host.log"
            $null = $h.Handle   # sin esto PowerShell 5.1 pierde el ExitCode
            Start-Sleep -Milliseconds 500
            Invoke-Checked "$Root\build\ki1.exe" (@("--data", $mame, "--join", "127.0.0.1:7850", "--net-lag", "50", "--net-loss", "5") + $common + @("saves\net_mix_guest.png"))
            $h | Wait-Process -Timeout 60
            if ($h.ExitCode -ne 0) { throw "El anfitrión (disco de placa) terminó con error $($h.ExitCode)" }
            if ((Get-FileHash "$Root\saves\net_mix_host.png").Hash -ne (Get-FileHash "$Root\saves\net_mix_guest.png").Hash) { throw "Con discos distintos, anfitrión e invitado terminaron distintos" }
            if ((Get-FileHash "$Root\saves\net_mix_host.png").Hash -ne (Get-FileHash "$Root\saves\net_rb0.png").Hash) { throw "Con discos distintos, la partida difiere de la local con el disco del anfitrión" }
            if (Select-String -Path "$Root\saves\net_mix_host.log" -Pattern "DESINCRON" -Quiet) { throw "Desincronización detectada (discos distintos)" }
            Write-Host "OK: anfitrión con disco de placa e invitado con disco de MAME, idénticos a la partida local"
        } else {
            Write-Host "(saltado) discos distintos: falta build\testdata — ejecuta 'pipeline.ps1 import'"
        }
    } finally { Pop-Location }
}

function Step-Pgo {
    # Exe sin código generado (como el de Releases) con instrumentación; se juega la pelea del smoke,
    # el attract y la prueba de rollback, y se funden los contadores en pgo\ki1.profdata.
    Use-Toolchain
    $b = "$Root\build-pgo"
    if (Test-Path $b) { Remove-Item -Recurse -Force $b }
    Invoke-Checked "cmake" @("-S", $Root, "-B", $b, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DKI_USE_GENERATED=OFF", "-DKI_PGO_GENERATE=ON")
    Invoke-Checked "cmake" @("--build", $b, "--target", "ki1")
    $env:LLVM_PROFILE_FILE = "$b\prof-%p.profraw"
    Push-Location $Root
    try {
        Invoke-Checked "$b\ki1.exe" @("--headless", "--input-script", "tests\vs_smoke.txt", "--frames", "2750")
        Invoke-Checked "$b\ki1.exe" @("--headless", "--frames", "6000")
        Invoke-Checked "$b\ki1.exe" @("--headless", "--rollback-test", "6", "--input-script", "tests\vs_smoke.txt", "--frames", "2000")
    } finally { Pop-Location; Remove-Item Env:LLVM_PROFILE_FILE }
    New-Item -ItemType Directory -Force "$Root\pgo" | Out-Null
    $raw = (Get-ChildItem "$b\*.profraw").FullName
    Invoke-Checked "llvm-profdata" (@("merge", "-o", "$Root\pgo\ki1.profdata") + $raw)
    Write-Host "OK: pgo\ki1.profdata (vuelve a compilar para usarlo)"
}

switch ($Step) {
    "verify"    { Step-Verify }
    "build"     { Step-Build }
    "capture"   { Step-Capture }
    "recompile" { Step-Recompile }
    "play"      { Step-Play }
    "smoke"     { Step-Smoke }
    "net"       { Step-Net }
    "import"    { Step-Import }
    "ui"        { Step-Ui }
    "pgo"       { Step-Pgo }
    "all"       { Step-Build; Step-Import; Step-Verify; Step-Capture; Step-Recompile }
    default     { throw "Paso desconocido: $Step" }
}
