# Barrido oráculo: descifra (chip) un dsp.img por cada IV único de la worklist.
# RAM volátil, sin OTP/reflash; restore automático por sparrow2_lk_dump.py. Firmware DJI: NO al repo.
param(
  [string]$Adb='<REPO_ROOT>\env\platform-tools\platform-tools\adb.exe',
  [string]$Work='<REPO_ROOT>\captures\_oracle_worklist.json',
  [string]$OutRoot='<REPO_ROOT>\captures\dsp-plain-oracle'
)
$ErrorActionPreference='Continue'
$env:Path=(Split-Path $Adb)+';'+$env:Path
$items = Get-Content -Raw $Work | ConvertFrom-Json
$sdr='<REPO_ROOT>\framework\sdr'
$pre = @('mb 0x6110bcc9 0x57','mb 0x6110b1b9 0xe7','mb 0x6110b200 0x04','mb 0x6110b201 0xe0')
$stagesFixed = @(
 'modem-pub_key:/vendor/modem_firmware/sparrow2/bootarea.img',
 'modem-sparrow-scp:/vendor/modem_firmware/sparrow2/za530_pro/scp.img',
 'modem-sparrow-info:/cali/sdr/nvram/share_info.bin',
 'modem-sparrow-amt:/cali/sdr/nvram/amt.bin',
 'modem-sparrow-pwr:/vendor/modem_firmware/sparrow2/za530_pro/pwr.bin',
 'modem-sparrow-cpnvram:/data/local/tmp/altimg/cpnvram.bin',
 'modem-sparrow-rfnvram:/cali/sdr/nvram/rf_nvram.bin',
 'modem-sparrow-ipc:/vendor/modem_firmware/sparrow2/za530_pro/ipc.bin',
 'modem-sparrow-dsp:/data/local/tmp/altimg/dsp.img')
# cpnvram snapshot una vez
& $Adb shell 'mkdir -p /data/local/tmp/altimg; cp /cali/sdr/nvram/cp_nvram.bin /data/local/tmp/altimg/cpnvram.bin' | Out-Null
$n=0; $ok=0; $fail=@()
foreach($it in $items){
  $n++
  $iv=$it.iv; $tag=$it.sha; $out=Join-Path $OutRoot $tag; $dst=Join-Path $out 'dsp.bin'
  if(Test-Path $dst){ Write-Host "[$n/$($items.Count)] $tag ($iv) ya existe, salto"; $ok++; continue }
  New-Item -ItemType Directory -Force -Path $out | Out-Null
  $src=$it.path -replace '/','\'; $src='<REPO_ROOT>\'+$src
  & $Adb push $src /data/local/tmp/altimg/dsp.img | Out-Null
  $g=((& $Adb shell 'sha256sum /data/local/tmp/altimg/dsp.img').Split(' ')[0])
  $w=(Get-FileHash -Algorithm SHA256 $src).Hash.ToLower()
  if($g -ne $w){ Write-Host "[$n] $iv SHA mismatch, salto"; $fail+=$iv; continue }
  $args=@('sparrow2_lk_dump.py','--outdir',$out)
  foreach($p in $pre){ $args+=@('--pre-cmd',$p) }
  foreach($s in $stagesFixed){ $args+=@('--stage',$s) }
  $args+=@('--region',"dsp:0x73200000:$($it.region)")
  Push-Location $sdr
  $res = & python @args 2>&1
  Pop-Location
  if(Test-Path $dst){ $ok++; Write-Host "[$n/$($items.Count)] $iv ($($it.prof)) OK -> $dst" }
  else{ $fail+=$iv; Write-Host "[$n/$($items.Count)] $iv ($($it.prof)) FALLO"; ($res | Select-Object -Last 3) | ForEach-Object { Write-Host "    $_" } }
}
Write-Host "=== sweep done: ok=$ok fail=$($fail.Count) [$($fail -join ',')] ==="
