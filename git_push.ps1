# --- НАСТРОЙКИ (Впиши свои данные один раз) ---
$GIT_NAME = "lagawkadobri-bot"
$GIT_EMAIL = "lagawkadobri@gmail.com"
# ----------------------------------------------

git config user.name $GIT_NAME
git config user.email $GIT_EMAIL

# Генерируем название коммита с текущей датой и временем
$timestamp = Get-Date -Format "yyyy-MM-dd HH:mm:ss"
$commitMessage = "Auto-backup: $timestamp"

Write-Host "Добавление файлов..." -ForegroundColor Cyan
git add -A

Write-Host "Создание коммита: $commitMessage" -ForegroundColor Cyan
git commit -m $commitMessage

Write-Host "Отправка на GitHub..." -ForegroundColor Yellow
git push

if ($LASTEXITCODE -eq 0) {
    Write-Host "УСПЕШНО ОТПРАВЛЕНО НА GITHUB!" -ForegroundColor Green
} else {
    Write-Host "ОШИБКА ОТПРАВКИ! Проверь интернет или статус git." -ForegroundColor Red
}
