// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {Settings} from 'lucide-react';
import {Button} from '@/components/ui/button';
import {Dialog, DialogContent, DialogHeader, DialogTitle, DialogTrigger} from '@/components/ui/dialog';
import {Tabs, TabsContent, TabsList, TabsTrigger} from '@/components/ui/tabs';
import {Switch} from '@/components/ui/switch';
import {MidiLearnContents} from '@/components/PreampModules/MidiModule/MidiLearnContents';
import {
    DISPLAY_HZ_CHOICES,
    STREAM_HZ_CHOICES,
    useSettingsStore,
    type DisplayHz,
    type StreamHz,
} from '@/stores/settingsStore';
import {resync} from '@/lib/sushi';
import {useParamStore} from '@/stores/paramStore';
import * as React from 'react';
import {useCallback, useEffect, useRef, useState} from 'react';
import {getDeviceSettings, setDeviceSettings, type DeviceSettings} from '@/lib/deviceSettingsApi';
import {SecurityPanel} from '@/components/SecurityPanel';
import {Slider} from '@/components/ui/slider';
import {FaceplatePalette} from '@/components/FaceplatePalette';
import {useParameterControl} from '@/hooks/useParameterControl';
import {makeKey} from '@/stores/paramStore';
import {useSendTargetsStore} from '@/stores/sendTargetsStore';
import {ModuleLayoutSettings} from '@/components/ModuleLayoutSettings';
import {DesktopAbout, DesktopAudioDevice, DesktopNetwork, DesktopWindow} from '@/components/DesktopSettings';
import {useDesktopHost} from '@/lib/desktopHost';
import {RoutingContents} from '@/components/PreampModules/RoutingModule/RoutingContents.tsx';
import {useAudioDeviceRouting} from '@/components/PreampModules/RoutingModule/useAudioDeviceRouting.ts';

const LED_BRIGHTNESS_KEY = makeKey('surface', 'surface', 'LED Brightness');

/**
 * Faceplate LED brightness (ParamId::LED_BRIGHTNESS): a DEVICE setting, not a browser one — it lives in
 * the engine, the bridge saves it in surface.json and replays it at every connection, so it is NOT in
 * settingsStore. Shown as % of the travel; the Pico byte is 1 + round(254 n^2), never fully dark.
 */
function FaceplateBrightness() {
    const external = useParamStore((s) => s.values[LED_BRIGHTNESS_KEY]?.v01);
    const {valueRaw, setValueRaw, onPointerDown, onPointerUp} = useParameterControl({
        trackName: 'surface',
        processorName: 'surface',
        parameterName: 'LED Brightness',
        valueDefault: 0.70711,
        sendUpdates: true,
        externalValue: external,
    });
    return (
        <div className="px-2 py-1.5" onPointerDown={onPointerDown} onPointerUp={onPointerUp}>
            <div className="flex items-center justify-between text-xs text-muted-foreground mb-2">
                <span>LED brightness</span>
                <span className="tabular-nums">{Math.round(valueRaw * 100)} %</span>
            </div>
            <Slider
                aria-label="Faceplate LED brightness"
                min={0}
                max={1}
                step={0.005}
                value={[valueRaw]}
                onValueChange={(v) => setValueRaw(Math.min(1, Math.max(0, v[0] ?? 0)))}
            />
        </div>
    );
}

// Standby delay choices (seconds); the bridge accepts 10..2540 in steps of 10.
const STANDBY_DELAY_CHOICES: {s: number; label: string}[] = [
    {s: 30, label: '30 s'},
    {s: 60, label: '1 min'},
    {s: 120, label: '2 min'},
    {s: 300, label: '5 min'},
    {s: 600, label: '10 min'},
    {s: 1800, label: '30 min'},
];

// Where the faceplate Send A / Send B pots can point (per-input send slots, SEND_SLOTS in
// ModuleInputs.tsx). 6 and 7 are the faceplate as printed: the external FX loops.
const SEND_TARGET_CHOICES: {slot: number; label: string}[] = [
    {slot: 6, label: 'FX A (external)'},
    {slot: 7, label: 'FX B (external)'},
    {slot: 1, label: 'Echo'},
    {slot: 4, label: 'Reverb'},
    {slot: 2, label: 'Grain'},
    {slot: 3, label: 'Roar'},
    {slot: 5, label: 'Dry → Moses'},
    {slot: 8, label: 'Punch filter'},
];

// What the Booth pot can drive: the booth level as printed, or a send of one input.
const BOOTH_INPUT_CHOICES: {input: number; label: string}[] = [
    {input: 0, label: 'Booth level'},
    {input: 1, label: 'Input A'},
    {input: 2, label: 'Input B'},
    {input: 3, label: 'Input C'},
    {input: 4, label: 'Input D'},
];

const selectCls =
    'bg-background border border-border rounded-md px-2 py-1.5 text-sm text-foreground ' +
    'focus:outline-none focus:ring-1 focus:ring-[#610BF5]/60 disabled:opacity-50';

type Choice = {value: number; label: string; disabled?: boolean};

/** A labelled native select. `value` undefined = unknown (device settings not loaded): shows blank. */
function ChoiceField({label, value, choices, disabled, onChange}: {
    label: string;
    value: number | undefined;
    choices: Choice[];
    disabled?: boolean;
    onChange: (v: number) => void;
}) {
    return (
        <label className="flex items-center justify-between gap-3 px-2 py-1.5 text-sm">
            <span>{label}</span>
            <select
                className={selectCls}
                value={value === undefined ? '' : String(value)}
                disabled={disabled}
                onChange={(e) => onChange(Number(e.target.value))}
            >
                {value === undefined && <option value="" />}
                {choices.map((c) => (
                    <option key={c.value} value={c.value} disabled={c.disabled}>{c.label}</option>
                ))}
            </select>
        </label>
    );
}

function SwitchField({label, checked, disabled, onChange}: {
    label: string;
    checked: boolean;
    disabled?: boolean;
    onChange: (v: boolean) => void;
}) {
    return (
        <label className="flex items-center justify-between gap-3 px-2 py-1.5 text-sm">
            <span>{label}</span>
            <Switch checked={checked} disabled={disabled} onCheckedChange={onChange} />
        </label>
    );
}

const SectionTitle = ({children}: {children: React.ReactNode}) => (
    <h3 className="px-2 pt-3 pb-1 text-xs uppercase tracking-wide text-muted-foreground">{children}</h3>
);

// Tabs by FUNCTION, not by host: the desktop app's own settings (story 7-11, lib/desktopHost.ts) go
// into Audio / Access / Display / About and only show inside its window. Audio also holds the routing
// (Inputs & Outputs, story 7.6) wherever the host declares routable I/O: where the sound comes in
// and goes out is one question, the sound card and its channels.
function settingsTabs(desktop: boolean, routable: boolean) {
    return [
        'Display',
        ...(desktop || routable ? ['Audio'] : []),
        'Faceplate',
        'MIDI',
        'Access',
        ...(desktop ? ['About'] : []),
        'Developer',
    ];
}

/**
 * Settings dialog, opened from the navbar gear: settings of the DEVICE and of this browser, one tab per
 * area. Settings of a module's sound stay in that module. Meters: enable, stream rate (network: the
 * bridge's /ws/meters push rate), display rate (render: meter rAF throttle), persisted in localStorage
 * and applied live (settingsStore / meters.ts). MIDI tab mounts only while shown, so the learn socket is
 * open only then (closing it disarms the bridge's learn gate).
 */
export function SettingsMenu() {
    const metersEnabled = useSettingsStore((s) => s.metersEnabled);
    const metersStreamHz = useSettingsStore((s) => s.metersStreamHz);
    const metersDisplayHz = useSettingsStore((s) => s.metersDisplayHz);
    const setMetersEnabled = useSettingsStore((s) => s.setMetersEnabled);
    const setMetersStreamHz = useSettingsStore((s) => s.setMetersStreamHz);
    const setMetersDisplayHz = useSettingsStore((s) => s.setMetersDisplayHz);

    // "Faceplate" tab: device settings (not per-browser), loaded each time the dialog opens, written
    // immediately on change; a failed write re-fetches the device state. No localStorage.
    const [device, setDevice] = useState<DeviceSettings | null>(null);
    // Shown in the dialog when the bridge did not take a change (venue wifi): the setting then visibly
    // snaps back, and this says why instead of letting the faceplate silently keep its old target.
    const [saveError, setSaveError] = useState(false);
    // `reqId` is bumped on every load and every write; only the latest request's result is applied,
    // so a slow GET or an out-of-order POST cannot overwrite a newer choice. A failed write re-fetches
    // instead of reverting to a local snapshot, so the UI shows what the bridge really holds.
    const reqId = useRef(0);
    const setSendTargets = useSendTargetsStore((s) => s.setTargets);
    // Only what the bridge confirmed (GET or POST reply) reaches the ghost-needle store: an optimistic
    // value left there by a failed write would put the needle on a send the engine is not driving.
    const applyDevice = useCallback((s: DeviceSettings) => {
        setDevice(s);
        setSendTargets(s.send_a_slot, s.send_b_slot, s.booth_input, s.booth_slot);
    }, [setSendTargets]);
    const fetchDevice = useCallback(() => {
        const id = ++reqId.current;
        getDeviceSettings()
            .then((s) => {
                if (id === reqId.current) applyDevice(s);
            })
            .catch((e) => {
                console.warn('device settings load failed', e);
                // Unknown state: disable the section until the next open reloads it.
                if (id === reqId.current) setDevice(null);
            });
    }, [applyDevice]);
    const loadDevice = useCallback((open: boolean) => {
        if (open) fetchDevice();
    }, [fetchDevice]);
    // Once at startup too: the ghost needles need the send-pot targets before the menu is ever opened.
    useEffect(() => {
        fetchDevice();
    }, [fetchDevice]);
    const updateDevice = (patch: Partial<DeviceSettings>) => {
        if (!device) return;
        const next = {...device, ...patch};
        const id = ++reqId.current;
        setDevice(next);
        setSaveError(false);
        setDeviceSettings(next)
            .then((s) => {
                if (id === reqId.current) applyDevice(s);
            })
            .catch((e) => {
                console.warn('device settings write failed', e);
                if (id === reqId.current) setSaveError(true);
                if (id === reqId.current) fetchDevice();
            });
    };

    const paramValues = useParamStore((s) => s.values);

    // Story 7.5 (D3): the password form keeps its own dialog, opened from the Security tab.
    const [securityOpen, setSecurityOpen] = useState(false);
    const {desktop} = useDesktopHost();
    const routable = useAudioDeviceRouting();

    return (
        <>
        <SecurityPanel open={securityOpen} onOpenChange={setSecurityOpen} />
        <Dialog onOpenChange={loadDevice}>
            <DialogTrigger asChild>
                <Button size="icon" variant="outline">
                    <Settings className="h-[1.2rem] w-[1.2rem]" />
                    <span className="sr-only">Settings</span>
                </Button>
            </DialogTrigger>
            <DialogContent className="sm:max-w-2xl h-[85vh] flex flex-col overflow-hidden" aria-describedby={undefined}>
                <DialogHeader>
                    <DialogTitle>Settings</DialogTitle>
                </DialogHeader>
                <Tabs defaultValue="Display" orientation="vertical" className="min-h-0 flex-1 md:flex-row">
                    <TabsList className="w-full overflow-x-auto justify-start md:w-36 md:h-auto md:flex-col md:items-stretch md:self-start">
                        {settingsTabs(desktop, routable).map((t) => (
                            <TabsTrigger key={t} value={t} className="md:justify-start">{t}</TabsTrigger>
                        ))}
                    </TabsList>
                    <div className="min-h-0 flex-1 overflow-y-auto">
                        <TabsContent value="Display">
                            <SectionTitle>Meters</SectionTitle>
                            <SwitchField label="Enabled" checked={metersEnabled} onChange={setMetersEnabled} />
                            <ChoiceField
                                label="Stream rate (network)"
                                value={metersStreamHz}
                                disabled={!metersEnabled}
                                choices={STREAM_HZ_CHOICES.map((hz) => ({value: hz, label: `${hz} Hz`}))}
                                onChange={(v) => setMetersStreamHz(v as StreamHz)}
                            />
                            <ChoiceField
                                label="Display rate (render)"
                                value={metersDisplayHz}
                                disabled={!metersEnabled}
                                choices={DISPLAY_HZ_CHOICES.map((hz) => ({
                                    value: hz,
                                    label: hz === 60 ? '60 Hz (max)' : `${hz} Hz`,
                                }))}
                                onChange={(v) => setMetersDisplayHz(v as DisplayHz)}
                            />
                            <SectionTitle>Modules</SectionTitle>
                            <ModuleLayoutSettings/>
                            {desktop && (
                                <>
                                    <SectionTitle>Window</SectionTitle>
                                    <DesktopWindow />
                                </>
                            )}
                        </TabsContent>
                        {(desktop || routable) && (
                            <TabsContent value="Audio">
                                {desktop && <DesktopAudioDevice />}
                                {routable && (
                                    <>
                                        <SectionTitle>Inputs &amp; Outputs</SectionTitle>
                                        <div className="px-2"><RoutingContents /></div>
                                    </>
                                )}
                            </TabsContent>
                        )}
                        <TabsContent value="Faceplate">
                            {saveError && (
                                <p className="px-2 py-1.5 text-xs text-destructive">
                                    Not saved on the device: check the connection and pick again.
                                </p>
                            )}
                            <SectionTitle>LEDs</SectionTitle>
                            <FaceplateBrightness />
                            <FaceplatePalette />
                            <SectionTitle>Standby</SectionTitle>
                            <SwitchField
                                label="Standby animation"
                                checked={device?.standby_enabled ?? false}
                                disabled={!device}
                                onChange={(v) => updateDevice({standby_enabled: v})}
                            />
                            <ChoiceField
                                label="Standby after"
                                value={device?.standby_delay_s}
                                disabled={!device || !device.standby_enabled}
                                choices={STANDBY_DELAY_CHOICES.map(({s, label}) => ({value: s, label}))}
                                onChange={(v) => updateDevice({standby_delay_s: v})}
                            />
                            <SectionTitle>Pots</SectionTitle>
                            {([
                                ['send_a_slot', 'send_b_slot', 'Send A pots drive'],
                                ['send_b_slot', 'send_a_slot', 'Send B pots drive'],
                            ] as const).map(([key, other, title]) => (
                                <ChoiceField
                                    key={key}
                                    label={title}
                                    value={device?.[key]}
                                    disabled={!device}
                                    choices={SEND_TARGET_CHOICES.map(({slot, label}) => ({
                                        value: slot,
                                        label,
                                        disabled: !!device && (
                                            device[other] === slot
                                            || (device.booth_input > 0 && device.booth_slot === slot)
                                        ),
                                    }))}
                                    onChange={(v) => updateDevice({[key]: v})}
                                />
                            ))}
                            <ChoiceField
                                label="Booth pot drives"
                                value={device?.booth_input}
                                disabled={!device}
                                choices={BOOTH_INPUT_CHOICES.map(({input, label}) => ({value: input, label}))}
                                onChange={(input) => {
                                    if (!device) return;
                                    // Entering a send: keep the chosen effect unless the send pots own it.
                                    const taken = (s: number) => s === device.send_a_slot || s === device.send_b_slot;
                                    const slot = input > 0 && taken(device.booth_slot)
                                        ? (SEND_TARGET_CHOICES.find((c) => !taken(c.slot))?.slot ?? device.booth_slot)
                                        : device.booth_slot;
                                    updateDevice({booth_input: input, booth_slot: slot});
                                }}
                            />
                            <ChoiceField
                                label="Booth pot effect"
                                value={device?.booth_slot}
                                disabled={!device || device.booth_input === 0}
                                choices={SEND_TARGET_CHOICES.map(({slot, label}) => ({
                                    value: slot,
                                    label,
                                    disabled: !!device && (device.send_a_slot === slot || device.send_b_slot === slot),
                                }))}
                                onChange={(v) => updateDevice({booth_slot: v})}
                            />
                        </TabsContent>
                        <TabsContent value="MIDI" className="px-2 pt-2">
                            <MidiLearnContents />
                        </TabsContent>
                        <TabsContent value="Access">
                            {desktop && (
                                <>
                                    <SectionTitle>Network</SectionTitle>
                                    <DesktopNetwork />
                                </>
                            )}
                            <SectionTitle>Password</SectionTitle>
                            <div className="px-2 py-1.5">
                                <Button variant="outline" onClick={() => setSecurityOpen(true)}>Password...</Button>
                            </div>
                        </TabsContent>
                        {desktop && (
                            <TabsContent value="About">
                                <DesktopAbout />
                            </TabsContent>
                        )}
                        <TabsContent value="Developer" className="px-2 pt-2 flex gap-2">
                            <Button variant="outline" onClick={() => void resync()}>Force resync</Button>
                            <Button variant="outline" onClick={() => console.log('Current State:', paramValues)}>
                                Print state
                            </Button>
                        </TabsContent>
                    </div>
                </Tabs>
            </DialogContent>
        </Dialog>
        </>
    );
}
