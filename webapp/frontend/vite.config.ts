import {defineConfig} from 'vite'
import react from '@vitejs/plugin-react'
import tailwindcss from '@tailwindcss/vite';
import path from "path"

// https://vite.dev/config/
export default defineConfig({
    plugins: [react(), tailwindcss()],
    resolve: {
        alias: {
            "@": path.resolve(__dirname, "./src"),
        },
    },
    server: {
        host: true,
        port: 5173,
        // Story 7.5 review decision D4 — make `vite dev` SAME-ORIGIN with the bridge.
        //
        // Before this, the dev SPA talked to `http://bela.local:8080` directly from
        // `http://localhost:5173`. Those are different hosts, so the pair is cross-SITE, and the
        // session cookie is `SameSite=Strict` — the browser stored it on login and then never attached
        // it to anything: not fetches, not gRPC-Web POSTs, not the `/ws/meters` upgrade. The bridge
        // grew a whole reflected-origin + `Allow-Credentials` code path to serve that topology, and it
        // could never work; it was also a hole, since it reflected ANY origin back with credentials
        // allowed. All of it is deleted, and this proxy is what replaces it.
        //
        // Same-origin dev also means dev exercises the same CORS-free path as production, so this
        // class of dev-only auth bug cannot come back.
        //
        // Point it at a device with NEXUS_BRIDGE_TARGET=http://<host>:8080 (default below).
        proxy: (() => {
            const target = process.env.NEXUS_BRIDGE_TARGET || 'http://bela.local:8080';
            const http = {target, changeOrigin: false};
            // `changeOrigin: false` on purpose: the bridge does not vhost, and forwarding the real
            // Origin keeps its logs honest about who called.
            return {
                '/api': http,
                // ws: true is required or the upgrade is proxied as a plain GET and the socket dies.
                '/ws': {...http, ws: true},
                // gRPC-Web is dispatched at the ROOT as /sushi_rpc.<Service>/<Method>, so it needs its
                // own rule — a '/api' prefix match would never see it.
                '^/sushi_rpc\\.': http,
            };
        })(),
    },
})
