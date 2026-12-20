@echo off
setlocal
cd /d "%~dp0"
call src\build.cmd || exit /b 1
call src\package.cmd || exit /b 1

cd /d "%~dp0"
set "release=ExplorerFolderBytes-1.0-Win11-x64"
if not exist "%release%" mkdir "%release%" || exit /b 1
for %%F in (Install.exe Uninstall.exe src\ExplorerFolderBytes.exe) do copy /y "%%F" "%release%\" >nul || exit /b 1
powershell.exe -NoProfile -Command "$ErrorActionPreference='Stop'; function Digest($path) { $sha=[Security.Cryptography.SHA256]::Create(); try { [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $path).Path))).Replace('-','') } finally { $sha.Dispose() } }; $out=$env:release; $zip=Join-Path $pwd ($out+'.zip'); Get-Content build.cmd -Encoding UTF8 | Where-Object { $_.StartsWith('::') } | ForEach-Object { $_.Substring(2).TrimStart() } | Set-Content ($out+'\README.txt') -Encoding UTF8; Set-Location $out; $files=@('ExplorerFolderBytes.exe','Install.exe','Uninstall.exe','README.txt'); $files | ForEach-Object { (Digest $_)+'  '+$_ } | Set-Content SHA256SUMS.txt -Encoding ASCII; Compress-Archive -LiteralPath ($files+'SHA256SUMS.txt') -DestinationPath $zip -Force" || exit /b 1
exit /b 0

:: Explorer Folder Bytes 1.0 для Windows 11 x64
:: Разработчик — demondmit67 (CVETOZAR)
:: https://github.com/demondmit67/ExplorerFolderBytes
::
:: Установка и обновление
::
:: 1. Распакуйте весь ZIP в одну папку. В ней должны быть пять файлов.
:: Install.exe — установка, обновление и смена режима
:: Uninstall.exe — удаление программы и автозапуска
:: ExplorerFolderBytes.exe — клиент для Проводника
:: README.txt — эта инструкция
:: SHA256SUMS.txt — контрольные суммы SHA-256 остальных четырёх файлов
::
:: 2. Запустите Install.exe двойным щелчком без повышения прав.
:: 3. Оставьте обычный режим для доступных папок. Для защищённых папок
:: выберите расширенный режим и отметьте хотя бы одну букву диска.
:: Выбор распространяется на все носители с указанными буквами.
:: Запрос Windows подтвердите под той же учётной записью администратора.
:: 4. В Проводнике выберите «Вид» → «Таблица» и включите столбец «Размер».
:: Щёлкните по заголовку столбца для сортировки.
::
:: Чтобы сменить режим, снова откройте Install.exe. Для удаления запустите
:: Uninstall.exe. Переход с системной установки и её удаление требуют
:: подтверждения Windows. Для обновления окна Проводника нажмите F5.
::
:: Сборка без цифровой подписи. Перед запуском сверьте SHA-256 архива
:: со значением на странице выпуска. При несовпадении не запускайте файлы.
:: https://github.com/demondmit67/ExplorerFolderBytes/releases/tag/v1.0
