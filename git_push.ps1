# --- SETTINGS ---
$GIT_NAME = "lagawkadobri-bot"
$GIT_EMAIL = "lagawkadobri@gmail.com"
# ----------------

git config user.name $GIT_NAME
git config user.email $GIT_EMAIL

$timestamp = Get-Date -Format "yyyy-MM-dd HH:mm:ss"
$commitMessage = "turel fix Wid + fix fundament + effect mining + ...: $timestamp"

Write-Host "Adding files..." -ForegroundColor Cyan
git add -A

Write-Host "Creating commit: $commitMessage" -ForegroundColor Cyan
git commit -m $commitMessage

Write-Host "Pushing to GitHub..." -ForegroundColor Yellow
git push

if ($LASTEXITCODE -eq 0) {
    Write-Host "SUCCESSFULLY PUSHED TO GITHUB!" -ForegroundColor Green
} else {
    Write-Host "PUSH FAILED! Check your internet or git status." -ForegroundColor Red
}
