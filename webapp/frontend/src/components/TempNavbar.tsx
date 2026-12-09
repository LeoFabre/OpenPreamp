// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import {FitText} from '@/components/FitText.tsx';
import * as React from 'react';
import {ModeToggle} from '@/components/mode-toggle.tsx';
import WSStatus from '@/components/WSStatus.tsx';
import {SettingsMenu} from '@/components/SettingsMenu.tsx';
import {MidiLearnMode} from '@/components/PreampModules/MidiModule/MidiLearnMode.tsx';
import {RainbowButton} from '@/components/RainbowButton.tsx';
import {MasterLimiterMeter} from '@/components/MasterLimiterMeter.tsx';
import {ModuleJumpBar} from '@/components/ModuleJumpBar.tsx';
import {cn} from '@/lib/utils';

export function TempNavbar() {
    const [isVisible, setIsVisible] = React.useState(true);
    const [lastScrollY, setLastScrollY] = React.useState(0);

    React.useEffect(() => {
        const handleScroll = () => {
            const currentScrollY = window.scrollY;
            if (document.documentElement.dataset.moduleJump) {   // a module button's scroll (ModuleJumpBar)
                setLastScrollY(currentScrollY);
                return;
            }

            // Show navbar when scrolling up, hide when scrolling down
            if (currentScrollY < lastScrollY || currentScrollY < 10) {
                setIsVisible(true);
            } else if (currentScrollY > lastScrollY && currentScrollY > 50) {
                setIsVisible(false);
            }

            setLastScrollY(currentScrollY);
        };

        window.addEventListener("scroll", handleScroll, {passive: true});
        return () => window.removeEventListener("scroll", handleScroll);
    }, [lastScrollY]);

    return (
        // Hidden, only the navbar row slides away: the module bar below it stays on top of the page.
        <div id="app-header" className={cn(
            "sticky w-full top-0 z-50 bg-background/95 backdrop-blur supports-[backdrop-filter]:bg-background/60 border-b transition-transform duration-300",
            isVisible ? "translate-y-0" : "-translate-y-16 md:-translate-y-20"
        )}>
            <div className="h-16 md:h-20 flex items-center px-2 md:px-4 overflow-x-auto scrollbar-thin">
                {/* Wordmark: the Dubplex face (Univox Dubplex, src/assets/fonts), single tone.
                    text-foreground = white in dark, stays legible in light. */}
                <div className="flex flex-1 min-w-0 items-center h-16 md:h-20 select-none pl-1 md:pl-2 pr-2">
                    <FitText min={11} max={24} hideIfTooLong className="w-full font-dubplex font-normal text-foreground">
                        OpenPreamp
                    </FitText>
                </div>
                <div className="ml-auto shrink-0 flex items-center gap-1 md:gap-2">
                    <MasterLimiterMeter className="hidden md:flex"/>
                    <WSStatus/>
                    <RainbowButton/>
                    <MidiLearnMode/>
                    <SettingsMenu/>
                    <ModeToggle/>
                </div>
            </div>
            <ModuleJumpBar/>
        </div>
    );
}