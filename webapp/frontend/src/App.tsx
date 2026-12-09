// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {useEffect, useRef} from 'react';
import {closeSushi, initSushi} from './lib/sushi.ts';
import {ThemeProvider} from '@/components/theme-provider.tsx';
import {TempNavbar} from '@/components/TempNavbar.tsx';
import Silk from "@/components/Silk.tsx";
import {Toaster} from "@/components/ui/sonner.tsx";
import {LoginGate} from "@/components/LoginGate.tsx";   // story 7.5: optional password
import {MODULES} from '@/lib/modules.tsx';
import {useVisibleModules} from '@/stores/moduleLayoutStore';
import {moduleAnchorId} from '@/lib/moduleIds';
import {DesktopAudioBanner} from '@/components/DesktopSettings.tsx';   // story 7-11: desktop window only

function App() {
    const didInit = useRef(false);
    const visibleModules = useVisibleModules();
    useEffect(() => {
        if (didInit.current) return; // avoids double init in StrictMode
        didInit.current = true;
        initSushi();

        return () => {
            closeSushi();
        };
    }, []);

    return (
        <ThemeProvider defaultTheme="dark" storageKey="vite-ui-theme">
            <Toaster/>
            <Silk
                speed={5}
                scale={1}
                color="#260A38"
                noiseIntensity={1.5}
                rotation={0}
            ></Silk>
            {/* Light-mode scrim: the Silk velvet is a fixed dark plane behind
                everything, so on its own it turns light mode dark and hides
                labels. This washes it to a faint lavender texture over the light
                background in light mode, and is fully transparent in dark mode
                (Silk shows at full strength, unchanged). */}
            <div className="fixed inset-0 -z-[9] pointer-events-none bg-background/85 dark:bg-transparent"/>
            {/* Story 7.5 — wraps the whole surface, because the password protects the whole surface as
                one unit (AC3). Inside the ThemeProvider/Silk so the login screen looks like the app
                rather than a bare browser form. A pass-through when no password is configured. */}
            <LoginGate>
            <div className="min-h-screen flex flex-col relative overflow-x-clip">
                <TempNavbar/>
                <DesktopAudioBanner/>
                <div className="flex-1 flex flex-col space-y-4 items-center justify-center mt-4">
                    {/* Order and visibility: Settings › Display › Modules (stores/moduleLayoutStore.ts). */}
                    {visibleModules.map((id) => (
                        // The anchor the header's module buttons scroll to (ModuleJumpBar).
                        <div key={id} id={moduleAnchorId(id)} className="flex w-full flex-col items-center">{MODULES[id]()}</div>
                    ))}
                </div>
            </div>
            </LoginGate>
        </ThemeProvider>
    );
}

export default App;