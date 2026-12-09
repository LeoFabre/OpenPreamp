// SPDX-License-Identifier: PolyForm-Shield-1.0.0
/**
 * Login gate (story 7.5).
 *
 * Renders its children unchanged unless the bridge says a password is configured AND we do not have a
 * live session. With no password this component is a pass-through that costs one `/api/capabilities`
 * call at mount — no login screen exists at all, which is AC8.
 */

import {useEffect, useState} from 'react';
import {
    getAuthState,
    login,
    onAuthState,
    probeSession,
    refreshCapabilities,
    type AuthState,
} from '@/lib/auth';

export function LoginGate({children}: {children: React.ReactNode}) {
    const [auth, setAuth] = useState<AuthState>(getAuthState);
    const [password, setPassword] = useState('');
    const [busy, setBusy] = useState(false);

    useEffect(() => onAuthState(setAuth), []);

    useEffect(() => {
        // Ask the host what it wants, then — only if it wants a password — find out whether the cookie
        // we may already hold is still good. Order matters: probing first would 401 on a host with no
        // password at all, because the probe target is gated.
        void (async () => {
            await refreshCapabilities();
            await probeSession();
        })();
    }, []);

    // `needsLogin` is the SINGLE condition, deliberately (review).
    //
    // It used to also require `auth.caps && auth.caps.auth_required`, which made the form unreachable in
    // exactly the situations that need it most: if `/api/capabilities` failed once, `caps` stayed null
    // forever and this returned the children — a fully mounted, permanently dead app with no way to log
    // in. Same when a password was set from the launcher while this tab was open: `caps.auth_required`
    // was a stale `false`, so every request 401'd and no prompt ever appeared. `needsLogin` is now only
    // ever true when the server said a password is required or a real 401 came back, and
    // `refreshCapabilities()` forces it false when no password is configured — so it is sufficient on
    // its own, and it is the only value that reflects a 401 we actually received.
    if (!auth.needsLogin) {
        return <>{children}</>;
    }

    const submit = async (e: React.FormEvent) => {
        e.preventDefault();
        if (!password || busy) return;
        setBusy(true);
        const ok = await login(password);
        setBusy(false);
        if (ok) setPassword('');
    };

    return (
        <div className="flex min-h-screen items-center justify-center p-6">
            {/* Theme tokens, not hardcoded neutrals (second review, 2026-10-29): this gate shows when a
                session expires MID-USE, inside the violet app, and it carried the same grey-box defect
                the 2026-07-28 browser pass fixed on the login page and the password panel. */}
            <form
                onSubmit={submit}
                className="w-full max-w-sm space-y-4 rounded-lg border border-border bg-card p-6 text-card-foreground"
            >
                <div className="space-y-1">
                    <h1 className="text-lg font-semibold">Password required</h1>
                    <p className="text-sm text-muted-foreground">
                        This preamp is protected by a password.
                    </p>
                </div>

                {auth.notice && (
                    <p role="status" className="rounded border border-border bg-input/30 p-2 text-sm">
                        {auth.notice}
                    </p>
                )}

                <input
                    type="password"
                    autoFocus
                    autoComplete="current-password"
                    value={password}
                    onChange={(e) => setPassword(e.target.value)}
                    placeholder="Password"
                    aria-label="Password"
                    className="border-input bg-input/30 focus:border-ring w-full rounded border px-3 py-2 outline-none"
                />

                {auth.error && (
                    <p role="alert" className="text-sm text-red-400">
                        {auth.error}
                    </p>
                )}

                <button
                    type="submit"
                    disabled={!password || busy}
                    className="w-full rounded bg-primary px-3 py-2 font-medium text-primary-foreground disabled:opacity-40"
                >
                    {busy ? 'Checking...' : 'Unlock'}
                </button>

                {/*
                  * Stated plainly rather than omitted: this stack has no TLS, so the password gates
                  * access on a network you trust — it does not encrypt anything. Saying so here is the
                  * difference between an informed choice and a false sense of security.
                  */}
                <p className="text-xs text-muted-foreground">
                    The connection is not encrypted. A password keeps casual users out on a network you
                    trust; it does not hide traffic from anyone able to capture it.
                    {auth.caps?.platform === 'desktop'
                        ? ' Forgotten it? Set a new one from the OpenPreamp window on the computer running it.'
                        : ' Forgotten it? Connect over USB-C and set a new one; physical access is the recovery path.'}
                </p>
            </form>
        </div>
    );
}
