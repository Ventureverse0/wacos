# Disables Mac-style Open/Save dialog: deletes keys created in HKCU (64 and 32 bit).
# Programs go back to using Windows dialog (open ones, on next open).
foreach ($raiz in 'HKCU:\Software\Classes\CLSID', 'HKCU:\Software\Classes\WOW6432Node\CLSID') {
    foreach ($clsid in '{DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7}', '{C0B4E2F3-BA21-4773-8DBA-335EC946EB8B}') {
        Remove-Item -Recurse -Force "$raiz\$clsid" -ErrorAction SilentlyContinue
    }
}
"Disabled: programs go back to using Windows dialog."
