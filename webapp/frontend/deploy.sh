#!/bin/bash
set -euo pipefail

# Configuration
PI_USER="mind"
PI_HOST="192.168.1.136"
PI_DEST="/opt/nexus/dist"
PROJECT_NAME="nexus-web-ui"

echo "🔨 Building project..."
npm run build

echo "📦 Creating deployment archive..."
cd dist
tar czf ../dist.tar.gz .
cd ..

echo "🚀 Deploying to Raspberry Pi..."
ssh -t ${PI_USER}@${PI_HOST} "sudo mkdir -p ${PI_DEST} && sudo chown -R ${PI_USER}:${PI_USER} ${PI_DEST}"

echo "📤 Uploading files..."
scp dist.tar.gz ${PI_USER}@${PI_HOST}:/tmp/

echo "📂 Extracting on Pi..."
ssh ${PI_USER}@${PI_HOST} "cd ${PI_DEST} && rm -rf ./* && tar xzf /tmp/dist.tar.gz && rm /tmp/dist.tar.gz"

echo "🔄 Restarting server..."
ssh -t ${PI_USER}@${PI_HOST} "sudo systemctl restart nexus"

echo "🧹 Cleaning up..."
rm dist.tar.gz

echo "✅ Deployment complete!"
