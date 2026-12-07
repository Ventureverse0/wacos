# Runs INSIDE VM, in open session (as admin). Runs vm-windows-mac-dentro.ps1 and shows summary in Notepad.
# Usage in VM: powershell -EP Bypass -File C:\SequoiaMac\rodar.ps1 aplicar|desfazer|estado
param([string]$Acao = 'aplicar')
$r = & C:\SequoiaMac\vm-windows-mac-dentro.ps1 -Acao $Acao *>&1 | ForEach-Object { "$_" }
$r | Set-Content "C:\SequoiaMac\resultado-$Acao.txt" -Encoding utf8
$res = @($r | Where-Object { $_ -match 'erro|aviso|falh|patch|pronto|prancha|Exception|desfeito|recursos|arquivo |devolvid|cache|VM build|sess|backup|Shell =' })
$res | Set-Content C:\SequoiaMac\resumo.txt -Encoding utf8
Start-Process notepad.exe C:\SequoiaMac\resumo.txt