// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// src/components/WSStatus.tsx
import { useEffect, useMemo, useState, type ComponentType } from "react";
import { Badge } from "@/components/ui/badge";
import { Tooltip, TooltipContent, TooltipProvider } from "@/components/ui/tooltip";
// The Radix primitive, not the shadcn wrapper: it sits under DropdownMenuTrigger asChild, which
// hands it a ref, and the wrapper is a plain function component (no forwardRef on React 18).
import { Trigger as TooltipTrigger } from "@radix-ui/react-tooltip";
import {
  DropdownMenu,
  DropdownMenuContent,
  DropdownMenuItem,
  DropdownMenuLabel,
  DropdownMenuSeparator,
  DropdownMenuTrigger,
} from "@/components/ui/dropdown-menu";
import { Activity, AlertTriangle, Cpu, HardDrive, RefreshCcw, Thermometer, Wifi, WifiOff } from "lucide-react";
import { StableLabel } from "@/components/StableLabel";
import { BRIDGE_URL, closeSushi, forceReconnect, initSushi, getBridgeSnapshot, onBridgeState, type BridgeStateSnapshot } from "@/lib/sushi";

type HealthSnapshot = {
  bridge?: boolean;
  engine_audio?: boolean;
  cpu_percent?: number | null;
  ram_percent?: number | null;
  temperature_c?: number | null;
  // Desktop only (null on the Bela): OpenPreamp's own share — app + engine + bridge.
  app_cpu_percent?: number | null;
  app_ram_percent?: number | null;
};

// Bridge health: the bridge polls the meter shm counter and system files every 1 s.
// GET /api/health returns audio status plus the host's CPU/RAM/temperature (the Bela, or the
// computer running the desktop app).
function useBridgeHealth(): HealthSnapshot | null {
  const [health, setHealth] = useState<HealthSnapshot | null>(null);
  useEffect(() => {
    let alive = true;
    const poll = async () => {
      try {
        // Absolute via BRIDGE_URL — a relative "/api/health" would hit the vite
        // dev server (localhost:5173) in dev instead of the device. In prod
        // BRIDGE_URL === window.location.origin, so this is unchanged there.
        const r = await fetch(`${BRIDGE_URL}/api/health`, { cache: "no-store" });
        const j = await r.json();
        if (alive) setHealth(j as HealthSnapshot);
      } catch {
        if (alive) setHealth(null);
      }
    };
    void poll();
    const id = window.setInterval(poll, 1000);
    return () => { alive = false; window.clearInterval(id); };
  }, []);
  return health;
}

type WsState = 0 | 1 | 2 | 3;

// ONE chip for the link and the audio (2026-11-30: there were two, "Connected" and "Audio OK").
// The audio only means something once the bridge is reachable, so the chip shows the link while it
// is down and the audio once it is up. Every text it can show — StableLabel sizes the chip to the
// longest, so a state change never changes its width (and never moves the buttons beside it).
const CHIP_LABELS = ["Connecting...", "Offline", "Connected", "Audio OK", "No audio"] as const;
type Chip = { label: typeof CHIP_LABELS[number]; cls: string; icon: ComponentType<{className?: string}>; spin: boolean };

function chipFor(readyState: WsState, engineAudio: boolean | null): Chip {
  if (readyState === 0 || readyState === 2)
    return { label: "Connecting...", cls: stateStyle(readyState), icon: RefreshCcw, spin: true };
  if (readyState !== 1)
    return { label: "Offline", cls: stateStyle(3), icon: WifiOff, spin: false };
  if (engineAudio === null)   // linked, but /api/health has not answered (yet)
    return { label: "Connected", cls: "bg-muted text-muted-foreground", icon: Wifi, spin: false };
  return engineAudio
    ? { label: "Audio OK", cls: stateStyle(1), icon: Activity, spin: false }
    : { label: "No audio", cls: "bg-destructive text-destructive-foreground hover:bg-destructive", icon: Activity, spin: false };
}

function stateLabel(readyState: WsState) {
  switch (readyState) {
    case 0:
      return "Connecting...";
    case 1:
      return "Connected";
    case 2:
      return "Closing";
    case 3:
      return "Closed";
    default:
      return "Unknown";
  }
}

function stateStyle(readyState: WsState) {
  switch (readyState) {
    case 1:
      return "bg-emerald-600 text-white hover:bg-emerald-600";
    case 0:
      return "bg-amber-500 text-white hover:bg-amber-500";
    case 2:
      return "bg-amber-700 text-white hover:bg-amber-700";
    case 3:
    default:
      return "bg-destructive text-destructive-foreground hover:bg-destructive";
  }
}

function finiteNumber(value: number | null | undefined): number | null {
  return typeof value === "number" && Number.isFinite(value) ? value : null;
}

function formatPercent(value: number | null | undefined): string {
  const n = finiteNumber(value);
  return n === null ? "--%" : `${Math.round(n)}%`;
}

/** OpenPreamp's own share, shown in brackets after the machine's: "(3%)", "(0.4%)". */
/** In the tooltip the same share is named: " (OpenPreamp: 3%)". */
function formatShare(value: number | null | undefined, prefix = ""): string {
  const n = finiteNumber(value);
  if (n === null) return "";
  return ` (${prefix}${n < 1 ? n.toFixed(1) : Math.round(n)}%)`;
}

function formatTemp(value: number | null | undefined): string {
  const n = finiteNumber(value);
  return n === null ? "--C" : `${Math.round(n)}C`;
}

function metricTone(value: number | null | undefined, warn: number, hot: number): string {
  const n = finiteNumber(value);
  if (n === null) return "bg-muted text-muted-foreground";
  if (n >= hot) return "bg-destructive text-destructive-foreground hover:bg-destructive";
  if (n >= warn) return "bg-amber-500 text-white hover:bg-amber-500";
  return "bg-secondary text-secondary-foreground hover:bg-secondary";
}

// Compact on narrow screens, so the navbar never scrolls sideways: the "CPU" word comes back
// from xl, OpenPreamp's own share from 2xl (the full numbers stay in the tooltip).
function MetricBadge({
  icon: Icon,
  label,
  value,
  share = "",
  className,
}: {
  icon: ComponentType<{className?: string}>;
  label: string;
  value: string;
  share?: string;
  className: string;
}) {
  return (
    <Badge className={`flex items-center gap-1 px-2 sm:px-2.5 py-1.5 text-xs font-medium rounded-full shadow-sm ${className}`}>
      <Icon className="h-3.5 w-3.5" />
      <span className="hidden xl:inline">{label}</span>
      <span>{value}</span>
      {share && <span className="hidden 2xl:inline">{share}</span>}
    </Badge>
  );
}

export default function WSStatus() {
  const [snap, setSnap] = useState<BridgeStateSnapshot>(() => getBridgeSnapshot());
  const health = useBridgeHealth();
  const engineAudio = health?.engine_audio ?? null;
  const cpuPercent = health?.cpu_percent ?? null;
  const ramPercent = health?.ram_percent ?? null;
  const temperatureC = health?.temperature_c ?? null;
  const appCpu = health?.app_cpu_percent ?? null;
  const appRam = health?.app_ram_percent ?? null;

  useEffect(() => {
    try {
      initSushi();
    } catch { /* empty */ }
    return onBridgeState(setSnap);
  }, []);

  const label = stateLabel(snap.readyState as WsState);
  const chip = useMemo(() => chipFor(snap.readyState as WsState, engineAudio), [snap.readyState, engineAudio]);
  const ChipIcon = chip.icon;

  return (
    <TooltipProvider delayDuration={150}>
      <DropdownMenu>
        <Tooltip>
          <DropdownMenuTrigger asChild>
            <TooltipTrigger asChild>
              <button type="button" aria-label={`Bridge: ${label}, ${chip.label}`}
                      className="flex items-center gap-1.5 rounded-full outline-none focus-visible:ring-2 focus-visible:ring-ring">
                <Badge className={`flex items-center gap-1 px-2 sm:px-2.5 py-1.5 text-xs font-medium rounded-full shadow-sm ${chip.cls}`}>
                  <ChipIcon className={`h-3.5 w-3.5 ${chip.spin ? "animate-spin" : ""}`} />
                  <StableLabel className="hidden sm:inline-grid" options={CHIP_LABELS} current={chip.label} />
                </Badge>
                <MetricBadge
                  icon={Cpu}
                  label="CPU"
                  value={formatPercent(cpuPercent)}
                  share={formatShare(appCpu)}
                  className={metricTone(cpuPercent, 75, 90)}
                />
                <MetricBadge
                  icon={HardDrive}
                  label="RAM"
                  value={formatPercent(ramPercent)}
                  share={formatShare(appRam)}
                  className={metricTone(ramPercent, 75, 90)}
                />
                <MetricBadge
                  icon={Thermometer}
                  label="TEMP"
                  value={formatTemp(temperatureC)}
                  className={`hidden sm:flex ${metricTone(temperatureC, 70, 85)}`}
                />
              </button>
            </TooltipTrigger>
          </DropdownMenuTrigger>

          <TooltipContent side="bottom" className="text-xs">
            <div className="space-y-1">
              <div className="font-medium">Bridge (gRPC-Web)</div>
              <div>Status: {label}</div>
              <div className="font-medium pt-1">Audio engine</div>
              <div>{engineAudio === null ? "Unknown (no /api/health)" : engineAudio ? "Running (audio flowing)" : "Stopped / no audio"}</div>
              <div className="font-medium pt-1">Machine</div>
              <div>CPU: {formatPercent(cpuPercent)}{formatShare(appCpu, "OpenPreamp: ")}</div>
              <div>RAM: {formatPercent(ramPercent)}{formatShare(appRam, "OpenPreamp: ")}</div>
              <div>Temperature: {formatTemp(temperatureC)}</div>
              {snap.url && <div>URL: {snap.url}</div>}
              {snap.lastMessageAt && (
                <div>Last msg: {new Date(snap.lastMessageAt).toLocaleTimeString()}</div>
              )}
              {snap.lastError && (
                <div className="flex items-center gap-1">
                  <AlertTriangle className="h-3.5 w-3.5" />
                  <span>Error</span>
                </div>
              )}
              {typeof snap.reconnects === "number" && snap.reconnects > 0 && (
                <div>Reconnects: {snap.reconnects}</div>
              )}
            </div>
          </TooltipContent>
        </Tooltip>

        <DropdownMenuContent align="end" className="w-56">
          <DropdownMenuLabel className="flex items-center justify-between">
            <span>Bridge (gRPC-Web)</span>
            <span className="text-xs text-muted-foreground">{label}</span>
          </DropdownMenuLabel>
          <DropdownMenuSeparator />
          <DropdownMenuItem onClick={forceReconnect} className="cursor-pointer">
            <RefreshCcw className="mr-2 h-4 w-4" />
            Reconnect
          </DropdownMenuItem>
          <DropdownMenuItem onClick={closeSushi} className="cursor-pointer">
            <WifiOff className="mr-2 h-4 w-4" />
            Close
          </DropdownMenuItem>

          {(snap.lastError || snap.lastMessageAt) && <DropdownMenuSeparator />}

          {snap.lastError && (
            <div className="px-2 py-1.5">
              <div className="text-xs font-medium mb-1">Last error</div>
              <div className="text-xs text-muted-foreground line-clamp-3">
                {snap.lastError}
              </div>
            </div>
          )}
          {snap.lastMessageAt && (
            <div className="px-2 py-1.5 text-xs text-muted-foreground">
              Last message at: {new Date(snap.lastMessageAt).toLocaleTimeString()}
            </div>
          )}
        </DropdownMenuContent>
      </DropdownMenu>
    </TooltipProvider>
  );
}
