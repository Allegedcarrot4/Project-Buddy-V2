#!/usr/bin/env pwsh
# =============================================================================
# deploy_to_hf.ps1
# Deploys the Project Buddy V2 voice proxy backend to your Hugging Face Space.
#
# Prerequisites (run once):
#   pip install huggingface_hub
#   huggingface-cli login   (paste your HF User Access Token)
#
# Usage:
#   .\deploy_to_hf.ps1
# =============================================================================
$ErrorActionPreference = "Stop"

$SPACE_URL   = "https://huggingface.co/spaces/Allegedcarrot4/project-buddy-v2"
$SPACE_DIR   = Join-Path $PSScriptRoot "hf-space-deploy"
$SOURCE_DIR  = $PSScriptRoot

# ---------------------------------------------------------------------------
# Read HF token for git authentication (stored by `hf auth login`)
# ---------------------------------------------------------------------------
$HF_TOKEN_FILE = Join-Path $env:USERPROFILE ".cache\huggingface\token"
$HF_TOKEN = ""
if (Test-Path $HF_TOKEN_FILE) {
    $HF_TOKEN = Get-Content $HF_TOKEN_FILE -Raw | Select-Object -First 1
    $HF_TOKEN = $HF_TOKEN.Trim()
}
if (-not $HF_TOKEN) {
    Write-Host "No HF token found at $HF_TOKEN_FILE" -ForegroundColor Red
    Write-Host "Please run: hf auth login" -ForegroundColor Red
    exit 1
}

# Configure git to authenticate with HF token via credential helper
& git config --global credential.helper store 2>&1 | Out-Null
$credFile = Join-Path $env:USERPROFILE ".git-credentials"
$credLine = "https://$HF_TOKEN@huggingface.co"
Add-Content -Path $credFile -Value $credLine
$GIT_URL = $SPACE_URL

Write-Host "=== Project Buddy V2 - HF Space Deployment ==" -ForegroundColor Cyan
Write-Host "Space URL: $SPACE_URL" -ForegroundColor Cyan
Write-Host ""

# ---------------------------------------------------------------------------
# 1. Verify huggingface_hub is installed and user is logged in
# ---------------------------------------------------------------------------
Write-Host "[1/6] Checking huggingface_hub authentication..." -ForegroundColor Yellow
$hfCheck = & hf auth whoami 2>&1
if ($LASTEXITCODE -ne 0) {
    Write-Host "NOT LOGGED IN. Please run:  hf auth login" -ForegroundColor Red
    Write-Host "Then re-run this script." -ForegroundColor Red
    exit 1
}
Write-Host "Authenticated as: $hfCheck" -ForegroundColor Green

# ---------------------------------------------------------------------------
# 2. Clone the Space repo
# ---------------------------------------------------------------------------
Write-Host "[2/6] Cloning Space repo..." -ForegroundColor Yellow
if (Test-Path $SPACE_DIR) {
    Write-Host "Removing existing deploy folder: $SPACE_DIR" -ForegroundColor Yellow
    Remove-Item $SPACE_DIR -Recurse -Force
}
& git clone $GIT_URL $SPACE_DIR
if ($LASTEXITCODE -ne 0) {
    Write-Host "git clone failed. Is the Space URL correct?" -ForegroundColor Red
    exit 1
}
Set-Location $SPACE_DIR
Write-Host "Cloned successfully." -ForegroundColor Green

# ---------------------------------------------------------------------------
# 3. Copy backend files into the Space repo
# ---------------------------------------------------------------------------
Write-Host "[3/6] Copying backend files..." -ForegroundColor Yellow
$filesToCopy = @(
    "app.py",
    "config.py",
    "errors.py",
    "audio_utils.py",
    "stt.py",
    "tts.py",
    "requirements.txt",
    "README.md",
    ".gitignore"
)

foreach ($file in $filesToCopy) {
    $src = Join-Path $SOURCE_DIR $file
    $dst = Join-Path $SPACE_DIR $file
    if (-not (Test-Path $src)) {
        Write-Host "WARNING: source file not found, skipping: $src" -ForegroundColor Yellow
        continue
    }
    Copy-Item $src $dst -Force
    Write-Host "  copied: $file"
}

# ---------------------------------------------------------------------------
# 4. Remove any stray Python cache
# ---------------------------------------------------------------------------
$pycache = Join-Path $SPACE_DIR "__pycache__"
if (Test-Path $pycache) {
    Remove-Item $pycache -Recurse -Force
}

# ---------------------------------------------------------------------------
# 5. Commit and push (triggers HF build)
# ---------------------------------------------------------------------------
Write-Host "[4/6] Committing and pushing to HF Space..." -ForegroundColor Yellow
& git config user.email "deployment@project-buddy-v2.local"
& git config user.name "Project Buddy V2 Deploy"
& git add -A
& git commit -m "Deploy Project Buddy V2 voice proxy backend" 2>&1 | Out-String
& git push origin main
if ($LASTEXITCODE -ne 0) {
    Write-Host "git push failed. Check your HF permissions on this Space." -ForegroundColor Red
    exit 1
}
Write-Host "Pushed successfully. HF will now build the Space." -ForegroundColor Green

# ---------------------------------------------------------------------------
# 6. Summary
# ---------------------------------------------------------------------------
Write-Host ""
Write-Host "=== Deployment complete ==" -ForegroundColor Cyan
Write-Host "Space URL: $SPACE_URL" -ForegroundColor Cyan
Write-Host "Build status: https://huggingface.co/spaces/Allegedcarrot4/project-buddy-v2" -ForegroundColor Cyan
Write-Host ""
Write-Host 'Next steps:' -ForegroundColor Yellow
Write-Host '1. Wait for the build to finish (check the Builds tab on your Space page).'
Write-Host '2. Test: curl https://Allegedcarrot4-project-buddy-v2.hf.space/health'
Write-Host '3. If you want API-key protection, add SPACE_API_KEY as a Space secret'
Write-Host '   (Settings -> Variables and secrets) and send X-API-Key with requests.'
Write-Host ""
Write-Host 'First call after sleep will be slow (cold start: 1-2 min for model load).' -ForegroundColor Yellow
