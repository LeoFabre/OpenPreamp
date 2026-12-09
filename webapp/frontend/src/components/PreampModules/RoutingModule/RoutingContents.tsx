// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * Inputs & Outputs — on-screen audio routing (story 7.6).
 *
 * **This component contains no knowledge of the product's I/O, and that is the point.** It renders
 * the declaration the bridge serves: the host's ports with their labels, which source/destination
 * kinds each accepts, how they pair into stereo stages, and the current device's real channel list.
 * There is no `platform === 'desktop'` test, no port table, no hardcoded channel count. AC2 requires
 * this, and story 7.9 is the reason: making the Bela's I/O selectable must be a change to what the
 * host DECLARES, not a change to this file. If 7.9 needs edits here beyond nothing, 7.6 built the
 * wrong thing.
 *
 * **Layout: a per-port LIST, not an N×M matrix** (decision D5). One row per port, each carrying its
 * own controls, so it wraps naturally and reads the same on a phone as on a desktop. That is what
 * keeps the no-horizontal-scroll rule without an `overflow-x-auto` escape hatch — and it is also what
 * makes 7.9 a payload change, since a list of N ports does not care what N is, whereas a hand-built
 * matrix encodes its own dimensions.
 *
 * **Three states, never conflated** (AC5): still loading; unreachable (with the reason); reachable
 * but with no audio device open. The third is not an error — the host is routable, there is simply
 * nothing to route to yet — and showing it as a failure would send the operator looking for a bug.
 */

import React from 'react';
import {toast} from 'sonner';
import {AlertTriangle, Cable, RotateCcw} from 'lucide-react';
import {Button} from '@/components/ui/button.tsx';
import {Badge} from '@/components/ui/badge.tsx';
import {onBridgeState} from '@/lib/sushi.ts';
import {
    applyRouting,
    channelLabel,
    fetchRouting,
    halfRoutedOutputs,
    isRouted,
    kindLabel,
    routeComplete,
    type Declaration,
    type PortDecl,
    type Route,
} from '@/lib/routingApi.ts';

// Same conventions as MidiLearnContents (the app's reference config panel): a native <select> with a
// shared class const (decision D4), and semantic theme tokens only — never hardcoded neutrals, which
// is the mistake SecurityPanel records: reading class names suggested the app was grey; opening it in
// a browser showed it is violet.
const labelCls = 'text-[11px] uppercase tracking-wide text-muted-foreground';
const selectCls =
    'bg-input/30 border border-border rounded-md px-2 py-1.5 text-sm text-foreground ' +
    'focus:outline-none focus:ring-1 focus:ring-ring disabled:opacity-50';

/** Do two routes mean the same thing? Used only to know whether there is anything to apply. */
function sameRoute(a: Route, b: Route): boolean {
    return a.kind === b.kind && a.device_ch === b.device_ch && a.bus === b.bus;
}

/**
 * One port's row.
 *
 * The kind selector is built from `port.allowed` — the host's list — and never from a local one. That
 * is how "System audio" is gated (story 7.8 left that here): a host without the mechanism simply does
 * not include it in `allowed`, so there is no second condition to keep in step.
 */
function PortRow({
    port,
    route,
    channels,
    problem,
    disabled,
    onChange,
}: {
    port: PortDecl;
    route: Route;
    channels: string[];
    problem: string | null;
    disabled: boolean;
    onChange: (next: Route) => void;
}) {
    const id = React.useId();

    function setKind(kind: string) {
        // Carry nothing across a kind change: a stale `device_ch` on a loopback route (or vice versa)
        // is exactly what the host refuses, and keeping it would let the UI submit a route whose
        // extra field contradicts its kind. Defaults are chosen so a fresh selection is COMPLETE
        // where a sensible default exists, and deliberately incomplete where it does not.
        if (kind === 'device') onChange({kind, device_ch: channels.length ? 0 : undefined});
        else if (kind === 'loopback') onChange({kind, bus: 'A'});
        else onChange({kind});
    }

    // The port may be routed to a channel this device does not have — a saved map outlives the
    // interface it was made on. Offer it anyway, labelled for what it is, rather than silently
    // snapping the value to something the operator did not choose.
    const chOptions = channels.map((_, i) => i);
    const cur = route.device_ch;
    const missing = route.kind === 'device' && typeof cur === 'number' && cur >= channels.length;

    return (
        <div
            className="flex flex-col gap-1 border-b border-border/40 py-2 last:border-b-0"
            data-testid={`routing-row-${port.label}`}
        >
            <div className="flex flex-wrap items-center gap-2">
                <span className="min-w-[8.5rem] text-sm font-medium text-foreground">{port.label}</span>

                <label className="sr-only" htmlFor={`${id}-kind`}>
                    {port.label} source
                </label>
                <select
                    id={`${id}-kind`}
                    className={selectCls}
                    value={route.kind}
                    disabled={disabled}
                    data-testid={`routing-kind-${port.label}`}
                    onChange={(e) => setKind(e.target.value)}
                >
                    {/* A kind the host reports but does not offer (an engine newer than this bundle)
                        must still appear, or the select would silently show a different route than the
                        one in force. */}
                    {(port.allowed.includes(route.kind) ? port.allowed : [route.kind, ...port.allowed]).map(
                        (k) => (
                            <option key={k} value={k}>
                                {kindLabel(k)}
                            </option>
                        ),
                    )}
                </select>

                {route.kind === 'device' && (
                    <>
                        <label className="sr-only" htmlFor={`${id}-ch`}>
                            {port.label} channel
                        </label>
                        <select
                            id={`${id}-ch`}
                            className={selectCls}
                            value={typeof cur === 'number' ? String(cur) : ''}
                            disabled={disabled || channels.length === 0}
                            data-testid={`routing-ch-${port.label}`}
                            onChange={(e) => onChange({kind: 'device', device_ch: Number(e.target.value)})}
                        >
                            {channels.length === 0 && <option value="">No channels</option>}
                            {missing && <option value={String(cur)}>Channel {cur! + 1} — not on this device</option>}
                            {chOptions.map((i) => (
                                <option key={i} value={String(i)}>
                                    {channelLabel(i, channels)}
                                </option>
                            ))}
                        </select>
                    </>
                )}

                {route.kind === 'loopback' && (
                    <>
                        <label className="sr-only" htmlFor={`${id}-bus`}>
                            {port.label} bus
                        </label>
                        <select
                            id={`${id}-bus`}
                            className={selectCls}
                            value={route.bus ?? ''}
                            disabled={disabled}
                            data-testid={`routing-bus-${port.label}`}
                            onChange={(e) => onChange({kind: 'loopback', bus: e.target.value})}
                        >
                            {!route.bus && <option value="">Pick a bus</option>}
                            <option value="A">FX A loop</option>
                            <option value="B">FX B loop</option>
                        </select>
                    </>
                )}
            </div>

            {problem && (
                <p role="alert" className="flex items-start gap-1.5 text-xs text-destructive">
                    <AlertTriangle className="mt-0.5 size-3.5 shrink-0" />
                    {problem}
                </p>
            )}
        </div>
    );
}

export function RoutingContents() {
    const [decl, setDecl] = React.useState<Declaration | null>(null);
    const [inRoutes, setInRoutes] = React.useState<Route[]>([]);
    const [outRoutes, setOutRoutes] = React.useState<Route[]>([]);
    const [loading, setLoading] = React.useState(true);
    const [loadError, setLoadError] = React.useState<string | null>(null);
    const [busy, setBusy] = React.useState(false);

    const load = React.useCallback(async () => {
        try {
            const d = await fetchRouting();
            setDecl(d);
            setInRoutes(d.inputs.map((p) => ({...p.route})));
            setOutRoutes(d.outputs.map((p) => ({...p.route})));
            setLoadError(null);
        } catch (e) {
            setLoadError(e instanceof Error ? e.message : String(e));
        } finally {
            setLoading(false);
        }
    }, []);

    React.useEffect(() => {
        void load();
    }, [load]);

    // Resync when the control transport comes back. A bridge restart (or a re-login) would otherwise
    // leave this panel showing a map from before — and on the desktop the device itself may have
    // changed while we were disconnected, which changes the channel list, not just the routes.
    // Mirrors MidiLearnContents' resync-on-reconnect.
    const wasOpen = React.useRef(false);
    React.useEffect(
        () =>
            onBridgeState((s) => {
                const open = s.readyState === 1;
                if (open && !wasOpen.current) void load();
                wasOpen.current = open;
            }),
        [load],
    );

    // ── The three states, kept apart ────────────────────────────────────────────────────────────
    if (loading) {
        return <p className="px-4 py-6 text-sm text-muted-foreground">Reading this host's inputs and outputs…</p>;
    }
    if (loadError || !decl) {
        return (
            <div className="px-4 py-6">
                <p role="alert" className="flex items-start gap-2 text-sm text-destructive">
                    <AlertTriangle className="mt-0.5 size-4 shrink-0" />
                    <span>
                        Could not read the routing from the host ({loadError ?? 'no answer'}). Nothing has been
                        changed.
                    </span>
                </p>
                <Button variant="outline" size="sm" className="mt-3" onClick={() => void load()}>
                    Try again
                </Button>
            </div>
        );
    }

    // The card is gated on `audio_device_routing`, which comes from this same declaration — but the two
    // reads are separate requests, so a host that stopped routing between them (engine restarted, a
    // build with no provider) would otherwise render an empty shell with an Apply button. Say what is
    // actually true instead.
    if (!decl.routable) {
        return (
            <p className="px-4 py-6 text-sm text-muted-foreground">
                This host does not offer audio routing. Its inputs and outputs are fixed.
            </p>
        );
    }

    const noDevice = decl.device_inputs.length === 0 && decl.device_outputs.length === 0;

    // Inputs are NOT subject to the half-routed guard (Story 7.6 code review): gather() reads each
    // input port independently, so an asymmetric mono input (one side routed, the other silent) is a
    // legal, audible config the host accepts — and a half-routed input already in patchbay.json must
    // not render as a permanent, un-appliable "problem". The guard is an OUTPUT-stage constraint only
    // (prepareOutputs skips a stereo stage unless BOTH of its ports route).
    const halfIn: Set<number> = new Set();
    const halfOut = halfRoutedOutputs(decl.outputs, outRoutes);

    function problemFor(ports: PortDecl[], routes: Route[], half: Set<number>, i: number): string | null {
        const r = routes[i];
        if (!routeComplete(r)) {
            return r.kind === 'device'
                ? 'Pick a channel, or set this port to something else.'
                : 'Pick a bus, or set this port to something else.';
        }
        if (half.has(i)) {
            const partner = ports[ports[i].pair!]?.label ?? 'its pair';
            return isRouted(r)
                ? `${partner} is not routed — a stereo stage is silenced unless BOTH sides are routed.`
                : `${partner} is routed — a stereo stage is silenced unless BOTH sides are routed.`;
        }
        return null;
    }

    const incomplete =
        inRoutes.some((r) => !routeComplete(r)) || outRoutes.some((r) => !routeComplete(r));
    // Half-routed OUTPUT stages are PREVENTED here rather than mirrored (inputs are independent — see
    // halfIn above). The host accepts them with a warning (they are legal, and an operator mid-edit
    // passes through the state), but silently "fixing" one by editing the port the user did not touch
    // would be worse: it would move audio somewhere nobody chose. So the offending rows say what is
    // wrong and Apply waits.
    const halfRouted = halfOut.size > 0;
    const dirty =
        inRoutes.some((r, i) => !sameRoute(r, decl.inputs[i].route)) ||
        outRoutes.some((r, i) => !sameRoute(r, decl.outputs[i].route));

    async function apply() {
        setBusy(true);
        try {
            const res = await applyRouting({inputs: inRoutes, outputs: outRoutes});
            if (!res.ok) {
                toast.error(`Routing: ${res.error ?? 'refused'}`);
                return;
            }
            for (const w of res.warnings) toast.warning(w);
            toast.success('Routing applied');
            // Adopt the host's own re-read surface rather than assuming ours took: it is the only
            // thing that knows what actually happened, and it also carries any device change.
            if (res.declaration) {
                setDecl(res.declaration);
                setInRoutes(res.declaration.inputs.map((p) => ({...p.route})));
                setOutRoutes(res.declaration.outputs.map((p) => ({...p.route})));
            } else {
                await load();
            }
        } catch (e) {
            toast.error(`Routing: ${e instanceof Error ? e.message : String(e)}`);
        } finally {
            setBusy(false);
        }
    }

    function revert() {
        if (!decl) return;
        setInRoutes(decl.inputs.map((p) => ({...p.route})));
        setOutRoutes(decl.outputs.map((p) => ({...p.route})));
    }

    return (
        <div className="flex w-full flex-col gap-4 px-4 pb-4">
            <div className="flex flex-wrap items-center gap-2">
                <Cable className="size-4 text-muted-foreground" />
                <span className="text-sm text-muted-foreground">Audio device:</span>
                <Badge variant="outline" data-testid="routing-device">
                    {decl.device_name || 'none open'}
                </Badge>
                <span className="text-xs text-muted-foreground">
                    {decl.device_inputs.length} in · {decl.device_outputs.length} out
                </span>
            </div>

            {noDevice && (
                <p className="text-sm text-muted-foreground">
                    No audio device is open, so there are no channels to route to yet. Pick one in the Nexus
                    Preamp window; the ports below can still be set and will take effect once a device opens.
                </p>
            )}

            {/* Inputs left, outputs right on wide screens; stacked on a phone. */}
            <div className="grid grid-cols-1 gap-x-8 gap-y-4 md:grid-cols-2">
            <section className="flex flex-col min-w-0">
                <h3 className={labelCls}>Inputs</h3>
                {decl.inputs.map((p, i) => (
                    <PortRow
                        key={`${p.label}-${i}`}
                        port={p}
                        route={inRoutes[i]}
                        channels={decl.device_inputs}
                        problem={problemFor(decl.inputs, inRoutes, halfIn, i)}
                        disabled={busy}
                        onChange={(next) =>
                            setInRoutes((prev) => prev.map((r, j) => (j === i ? next : r)))
                        }
                    />
                ))}
            </section>

            <section className="flex flex-col min-w-0">
                <h3 className={labelCls}>Outputs</h3>
                {decl.outputs.map((p, i) => (
                    <PortRow
                        key={`${p.label}-${i}`}
                        port={p}
                        route={outRoutes[i]}
                        channels={decl.device_outputs}
                        problem={problemFor(decl.outputs, outRoutes, halfOut, i)}
                        disabled={busy}
                        onChange={(next) =>
                            setOutRoutes((prev) => prev.map((r, j) => (j === i ? next : r)))
                        }
                    />
                ))}
            </section>
            </div>

            <div className="flex flex-wrap items-center gap-2">
                <Button
                    size="sm"
                    disabled={busy || !dirty || incomplete || halfRouted}
                    onClick={() => void apply()}
                    data-testid="routing-apply"
                >
                    {busy ? 'Applying…' : 'Apply'}
                </Button>
                <Button
                    variant="outline"
                    size="sm"
                    disabled={busy || !dirty}
                    onClick={revert}
                    data-testid="routing-revert"
                >
                    <RotateCcw className="size-3.5" />
                    Revert
                </Button>
                {(incomplete || halfRouted) && (
                    <span className="text-xs text-muted-foreground">
                        Resolve the notes above to apply.
                    </span>
                )}
                {!dirty && !incomplete && !halfRouted && (
                    <span className="text-xs text-muted-foreground">Saved on this machine.</span>
                )}
            </div>
        </div>
    );
}

export default RoutingContents;
