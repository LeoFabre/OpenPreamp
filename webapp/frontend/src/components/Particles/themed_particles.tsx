// SPDX-License-Identifier: PolyForm-Shield-1.0.0
import { useEffect, useMemo, useRef, useState } from "react";
import Particles, { initParticlesEngine } from "@tsparticles/react";
import { loadSlim } from "@tsparticles/slim";
import particlesOptionsDark from "@/components/Particles/particlesDark.json";
import particlesOptionsLight from "@/components/Particles/particlesLight.json";
import type { ISourceOptions } from "@tsparticles/engine";
import { useTheme } from "@/components/theme-provider.tsx";

export function ThemedParticles() {
  const [ready, setReady] = useState(false);
  const didInit = useRef(false);

  // init tsparticles une seule fois
  useEffect(() => {
    if (didInit.current) return;
    didInit.current = true;
    initParticlesEngine(async (engine) => {
      await loadSlim(engine);
    }).then(() => setReady(true));
  }, []);

  const { theme } = useTheme();

  const media = useMemo(() => window.matchMedia("(prefers-color-scheme: dark)"), []);
  const [systemDark, setSystemDark] = useState<boolean>(media.matches);

  useEffect(() => {
    const handler = (e: MediaQueryListEvent) => setSystemDark(e.matches);
    media.addEventListener("change", handler);
    return () => media.removeEventListener("change", handler);
  }, [media]);

  const effectiveTheme = useMemo<"dark" | "light">(() => {
    if (theme === "system") return systemDark ? "dark" : "light";
    return theme;
  }, [theme, systemDark]);

  const options = useMemo<ISourceOptions>(() => {
    return (effectiveTheme === "dark" ? particlesOptionsDark : particlesOptionsLight) as ISourceOptions;
  }, [effectiveTheme]);

  if (!ready) return null;

  return <Particles id="tsparticles" options={options} />;
}
