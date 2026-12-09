// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * Password panel (story 7.5 review, decision D3).
 *
 * **Why this component exists.** When 7.5 shipped, `POST /api/auth/password` was reachable from nothing:
 * the JUCE launcher can only set the FIRST password (its POST is unauthenticated by placement, so it
 * 401s forever once one exists), and the SPA had no caller for the endpoint at all — `logout()` was
 * exported and never called, so there was not even a way to end a session. Task 5 requires setting,
 * changing AND clearing to work without editing a file by hand; on the appliance there was no setting
 * path either. This panel is that path.
 *
 * It also surfaces the credential's PROVENANCE. The appliance cannot prevent a stranger on the show
 * network from claiming an unclaimed box (decision D2: no pre-shared secret, no proof of physical
 * presence), so the answer is recovery plus visibility. If the password was set from a non-loopback
 * peer, the operator is told which one, here — a visible takeover is a nuisance, a silent one is an
 * incident.
 */

import {useEffect, useState} from 'react';
import {Button} from '@/components/ui/button';
import {
    Dialog,
    DialogContent,
    DialogDescription,
    DialogFooter,
    DialogHeader,
    DialogTitle,
} from '@/components/ui/dialog';
import {
    getAuthState,
    logout,
    onAuthState,
    refreshProvenance,
    setPassword,
    type AuthState,
} from '@/lib/auth';

/** Must match `auth::MIN_PASSWORD_LEN` in the bridge. Checked here only to fail fast, never as law. */
const MIN_LEN = 8;

/**
 * Theme TOKENS, not hardcoded neutrals.
 *
 * The first version used `bg-neutral-900 border-neutral-700`, which put grey fields inside a violet
 * app. Reading the class names suggested the app was neutral; opening the dialog in a browser showed it
 * is not. Semantic classes inherit whatever the theme actually is.
 */
/// `bg-input/30`, not `bg-background`: the dialog surface IS `bg-background`, so a field painted the
/// same colour was distinguishable only by its 1px border. This is the shadcn dark-mode input
/// convention, and it gives the field a subtle fill that separates it from the surface it sits on.
const FIELD =
    'border-input bg-input/30 focus:border-ring w-full rounded border px-3 py-2 outline-none';

export function SecurityPanel({open, onOpenChange}: {open: boolean; onOpenChange: (v: boolean) => void}) {
    const [auth, setAuth] = useState<AuthState>(getAuthState);
    const [pw, setPw] = useState('');
    const [pw2, setPw2] = useState('');
    const [busy, setBusy] = useState(false);
    const [msg, setMsg] = useState<{kind: 'ok' | 'err'; text: string} | null>(null);

    useEffect(() => onAuthState(setAuth), []);
    useEffect(() => {
        if (open && auth.caps?.auth_required) void refreshProvenance();
        if (open) {
            setPw('');
            setPw2('');
            setMsg(null);
        }
    }, [open, auth.caps?.auth_required]);

    const hasPassword = auth.caps?.auth_required ?? false;

    // May this connection manage the password at all? Physical presence (loopback or the USB-C gadget
    // interface) may always, with no session; from the network you may only CHANGE an existing password,
    // and only while logged in — the first one has to be set from the device, because until a credential
    // exists there is nothing to authenticate against and the appliance binds 0.0.0.0 on a show network.
    // `undefined` means an older bridge that does not report the field: assume allowed and let the
    // server refuse, rather than hiding a form that might work.
    const physical = auth.caps?.auth_can_manage ?? true;
    const canManage = physical || hasPassword;

    const apply = async (next: string | null) => {
        setBusy(true);
        setMsg(null);
        const res = await setPassword(next);
        setBusy(false);
        if (!res.ok) {
            setMsg({kind: 'err', text: res.error});
            return;
        }
        setPw('');
        setPw2('');
        setMsg({
            kind: 'ok',
            text:
                next === null
                    ? 'Password removed. The control surface is open again.'
                    : 'Password set. Every open session was signed out, including this one. Log in again.',
        });
    };

    const submit = async (e: React.FormEvent) => {
        e.preventDefault();
        if (busy) return;
        // Code points, like the bridge counts them (`pw.chars().count()`): `.length` is UTF-16 units,
        // so four emoji passed here and were refused there (second review, 2026-10-29).
        if ([...pw].length < MIN_LEN) {
            setMsg({kind: 'err', text: `Use at least ${MIN_LEN} characters.`});
            return;
        }
        if (pw !== pw2) {
            setMsg({kind: 'err', text: 'The two passwords do not match.'});
            return;
        }
        await apply(pw);
    };

    return (
        <Dialog open={open} onOpenChange={onOpenChange}>
            <DialogContent className="sm:max-w-md">
                <DialogHeader>
                    <DialogTitle>Password</DialogTitle>
                    <DialogDescription>
                        {hasPassword
                            ? 'This preamp is password-protected.'
                            : 'This preamp has no password. Anyone who can reach it can control it.'}
                    </DialogDescription>
                </DialogHeader>

                {/* Decision D2 — a credential set from somewhere other than this box is worth saying out
                    loud, because on the appliance that claim cannot be prevented, only noticed. */}
                {auth.provenance?.set_remotely && (
                    <p
                        role="alert"
                        className="rounded border border-amber-500/40 bg-amber-500/10 p-2 text-xs text-amber-300"
                    >
                        This password was set from <strong>{auth.provenance.set_by}</strong>
                        {auth.provenance.set_at
                            ? ` on ${new Date(auth.provenance.set_at * 1000).toLocaleString()}`
                            : ''}
                        , not from this machine. If that was not you, remove it below and set your own.
                    </p>
                )}

                {!canManage && (
                    <p className="rounded border border-neutral-700 bg-neutral-900 p-3 text-sm text-neutral-300">
                        The first password has to be set <strong>from the device itself</strong>: connect
                        over USB-C, or open this app on the machine running the preamp. Until a password
                        exists there is nothing to log in with, so anyone who can reach this box over the
                        network could otherwise claim it and lock you out.
                    </p>
                )}

                {canManage && !physical && (
                    <p className="text-xs text-muted-foreground">
                        You can change or remove the password from here because you are logged in.
                        Forgotten it? Connect over USB-C. Physical access is the recovery path.
                    </p>
                )}

                {canManage && <form onSubmit={submit} className="space-y-3">
                    <input
                        type="password"
                        autoComplete="new-password"
                        value={pw}
                        onChange={(e) => setPw(e.target.value)}
                        placeholder={hasPassword ? 'New password' : 'Password'}
                        aria-label={hasPassword ? 'New password' : 'Password'}
                        className={FIELD}
                    />
                    <input
                        type="password"
                        autoComplete="new-password"
                        value={pw2}
                        onChange={(e) => setPw2(e.target.value)}
                        placeholder="Repeat"
                        aria-label="Repeat the password"
                        className={FIELD}
                    />

                    {msg && (
                        <p
                            role="alert"
                            className={msg.kind === 'ok' ? 'text-sm text-emerald-400' : 'text-sm text-red-400'}
                        >
                            {msg.text}
                        </p>
                    )}

                    <p className="text-xs text-muted-foreground">
                        At least {MIN_LEN} characters. The connection is not encrypted: a password keeps
                        casual users out on a network you trust, it does not hide traffic from anyone able
                        to capture it. Changing or removing it signs out every open session.
                    </p>

                    <DialogFooter className="gap-2 sm:justify-between">
                        <div className="flex gap-2">
                            {hasPassword && (
                                // `destructive`, not `outline`: removing the password is irreversible
                                // from the network side and leaves the box open. Styling it the same as
                                // "Sign out" gave an irreversible action and a harmless one identical
                                // weight, which the browser pass made obvious.
                                <Button
                                    type="button"
                                    variant="destructive"
                                    disabled={busy}
                                    onClick={() => void apply(null)}
                                >
                                    Remove password
                                </Button>
                            )}
                            {hasPassword && (
                                <Button type="button" variant="outline" disabled={busy} onClick={() => void logout()}>
                                    Sign out
                                </Button>
                            )}
                        </div>
                        <Button type="submit" disabled={busy || !pw}>
                            {busy ? 'Working...' : hasPassword ? 'Change password' : 'Set password'}
                        </Button>
                    </DialogFooter>
                </form>}
            </DialogContent>
        </Dialog>
    );
}
