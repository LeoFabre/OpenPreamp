# Configuration
$PI_USER = "mind"
$PI_HOST = "192.168.1.136"
$PI_DEST = "/opt/nexus/dist"

Write-Host "Building project..." -ForegroundColor Cyan
npm run build

if ($LASTEXITCODE -ne 0) {
    Write-Host "Build failed!" -ForegroundColor Red
    exit 1
}

Write-Host "Creating deployment archive..." -ForegroundColor Cyan
Compress-Archive -Path "dist\*" -DestinationPath "dist.zip" -Force

Write-Host "Deploying to Raspberry Pi..." -ForegroundColor Cyan
ssh -t ${PI_USER}@${PI_HOST} "sudo mkdir -p ${PI_DEST} && sudo chown -R ${PI_USER}:${PI_USER} ${PI_DEST}"

Write-Host "Uploading files..." -ForegroundColor Cyan
scp dist.zip ${PI_USER}@${PI_HOST}:/tmp/

Write-Host "Extracting on Pi..." -ForegroundColor Cyan
ssh ${PI_USER}@${PI_HOST} "rm -rf ${PI_DEST}/* && cd ${PI_DEST} && unzip -q /tmp/dist.zip && rm /tmp/dist.zip"

Write-Host "Restarting server..." -ForegroundColor Cyan
ssh ${PI_USER}@${PI_HOST} "sudo systemctl restart nexus"

Write-Host "Cleaning up..." -ForegroundColor Cyan
Remove-Item dist.zip

Write-Host "Deployment complete!" -ForegroundColor Green
