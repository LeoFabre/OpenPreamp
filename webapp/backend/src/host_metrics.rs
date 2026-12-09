// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! Host CPU / RAM / temperature for `GET /api/health` (the navbar's machine stats).
//!
//! Linux (the Bela, and the Linux host-test box) reads `/proc` and `/sys/class/thermal` directly:
//! no dependency, nothing new on the 442 MB appliance. Elsewhere (the desktop bridge on macOS and
//! Windows, 2026-11-30) the `sysinfo` crate, target-gated in Cargo.toml so the Bela never builds it.
//! There, CPU and RAM are the whole machine's; the temperature is the hottest CPU/SoC sensor
//! sysinfo can read, `None` when it cannot (common on Windows without admin rights).
//!
//! `Sampler::sample()` is called once a second; CPU % is the busy share since the previous call.

#[derive(Clone, Copy, Debug, Default)]
pub struct SystemMetrics {
    pub cpu_percent: Option<f32>,
    pub ram_percent: Option<f32>,
    pub temperature_c: Option<f32>,
    /// Desktop only: the share of the machine taken by OpenPreamp itself — the app process (which
    /// runs the engine in-process) plus this bridge — on the same scale as `cpu_percent` /
    /// `ram_percent`. `None` on the Bela, and when the bridge was not spawned by the app.
    pub app_cpu_percent: Option<f32>,
    pub app_ram_percent: Option<f32>,
}

#[cfg(target_os = "linux")]
pub use linux::Sampler;
#[cfg(not(target_os = "linux"))]
pub use portable::Sampler;

#[cfg(target_os = "linux")]
mod linux {
    use super::SystemMetrics;
    use std::path::Path;

    #[derive(Clone, Copy, Debug, Default)]
    struct CpuTimes {
        idle: u64,
        total: u64,
    }

    pub struct Sampler {
        last_cpu: Option<CpuTimes>,
    }

    impl Sampler {
        pub fn new() -> Self {
            Self { last_cpu: read_cpu_times() }
        }

        pub fn sample(&mut self) -> SystemMetrics {
            let current = read_cpu_times();
            let cpu_percent = match (self.last_cpu, current) {
                (Some(prev), Some(cur)) => cpu_percent_between(prev, cur),
                _ => None,
            };
            self.last_cpu = current;
            SystemMetrics {
                cpu_percent,
                ram_percent: read_ram_percent(),
                temperature_c: read_temperature_c(),
                ..SystemMetrics::default()
            }
        }
    }

    fn read_cpu_times() -> Option<CpuTimes> {
        let stat = std::fs::read_to_string("/proc/stat").ok()?;
        let line = stat.lines().next()?;
        let mut parts = line.split_whitespace();
        if parts.next()? != "cpu" {
            return None;
        }

        let values: Vec<u64> = parts.filter_map(|s| s.parse::<u64>().ok()).collect();
        if values.len() < 4 {
            return None;
        }

        let idle = values.get(3).copied().unwrap_or(0) + values.get(4).copied().unwrap_or(0);
        let total = values.iter().copied().sum();
        Some(CpuTimes { idle, total })
    }

    fn cpu_percent_between(prev: CpuTimes, current: CpuTimes) -> Option<f32> {
        let total_delta = current.total.checked_sub(prev.total)?;
        if total_delta == 0 {
            return None;
        }
        let idle_delta = current.idle.saturating_sub(prev.idle);
        let busy = total_delta.saturating_sub(idle_delta);
        Some(((busy as f32 / total_delta as f32) * 100.0).clamp(0.0, 100.0))
    }

    fn parse_meminfo_kb(meminfo: &str, key: &str) -> Option<u64> {
        meminfo.lines().find_map(|line| {
            let value = line.strip_prefix(key)?;
            value.split_whitespace().next()?.parse::<u64>().ok()
        })
    }

    fn read_ram_percent() -> Option<f32> {
        let meminfo = std::fs::read_to_string("/proc/meminfo").ok()?;
        let total = parse_meminfo_kb(&meminfo, "MemTotal:")?;
        let available = parse_meminfo_kb(&meminfo, "MemAvailable:")
            .or_else(|| parse_meminfo_kb(&meminfo, "MemFree:"))?;
        if total == 0 {
            return None;
        }
        let used = total.saturating_sub(available);
        Some(((used as f32 / total as f32) * 100.0).clamp(0.0, 100.0))
    }

    fn read_temperature_file(path: &Path) -> Option<f32> {
        let raw = std::fs::read_to_string(path).ok()?;
        let value = raw.trim().parse::<f32>().ok()?;
        let celsius = if value.abs() > 1000.0 { value / 1000.0 } else { value };
        if (-40.0..=125.0).contains(&celsius) {
            Some(celsius)
        } else {
            None
        }
    }

    fn read_temperature_c() -> Option<f32> {
        let thermal_root = Path::new("/sys/class/thermal");
        let mut fallback = None;
        if let Ok(entries) = std::fs::read_dir(thermal_root) {
            for entry in entries.flatten() {
                let path = entry.path();
                let Some(name) = path.file_name().and_then(|s| s.to_str()) else {
                    continue;
                };
                if !name.starts_with("thermal_zone") {
                    continue;
                }
                let temp = read_temperature_file(&path.join("temp"));
                if fallback.is_none() {
                    fallback = temp;
                }
                let zone_type = std::fs::read_to_string(path.join("type"))
                    .unwrap_or_default()
                    .to_ascii_lowercase();
                if temp.is_some() && (zone_type.contains("cpu") || zone_type.contains("soc")) {
                    return temp;
                }
            }
        }
        fallback
    }
}

#[cfg(not(target_os = "linux"))]
mod portable {
    use super::SystemMetrics;
    use sysinfo::{Components, Pid, ProcessRefreshKind, ProcessesToUpdate, System};

    pub struct Sampler {
        sys: System,
        components: Components,
        /// This bridge and the app that spawned it (desktop only; see `own_pids`).
        own: Vec<Pid>,
    }

    /// The desktop launcher spawns the bridge directly (fork/exec, CreateProcessW) and says so
    /// with NEXUS_PLATFORM=desktop, so the parent process IS the app, engine included. Run by
    /// hand (a shell as parent), the bridge reports no app share rather than the shell's.
    fn own_pids(sys: &mut System) -> Vec<Pid> {
        if std::env::var("NEXUS_PLATFORM").ok().as_deref() != Some("desktop") {
            return Vec::new();
        }
        let Ok(me) = sysinfo::get_current_pid() else { return Vec::new() };
        sys.refresh_processes_specifics(ProcessesToUpdate::Some(&[me]), false, ProcessRefreshKind::nothing());
        match sys.process(me).and_then(|p| p.parent()) {
            Some(app) => vec![me, app],
            None => vec![me],
        }
    }

    impl Sampler {
        pub fn new() -> Self {
            let mut sys = System::new();
            sys.refresh_cpu_usage();   // the first reading is the baseline the next one diffs
            let own = own_pids(&mut sys);
            let mut s = Self { sys, components: Components::new_with_refreshed_list(), own };
            s.refresh_own();
            s
        }

        fn refresh_own(&mut self) {
            if !self.own.is_empty() {
                self.sys.refresh_processes_specifics(
                    ProcessesToUpdate::Some(&self.own),
                    true,
                    ProcessRefreshKind::nothing().with_cpu().with_memory(),
                );
            }
        }

        pub fn sample(&mut self) -> SystemMetrics {
            self.sys.refresh_cpu_usage();
            self.sys.refresh_memory();
            self.components.refresh(false);
            self.refresh_own();

            let cpu = self.sys.global_cpu_usage();
            let total = self.sys.total_memory();
            // macOS: what Activity Monitor calls "Memory Used". sysinfo's total - available counts
            // most of the file cache macOS keeps by design, which read ~88 % on a Mac Activity
            // Monitor put at ~79 % — a RAM chip that is always amber. Elsewhere: total - available.
            #[cfg(target_os = "macos")]
            let used = macos::used_bytes();
            #[cfg(not(target_os = "macos"))]
            let used = Some(total.saturating_sub(self.sys.available_memory()));
            let ram = used
                .filter(|_| total > 0)
                .map(|u| (u as f32 / total as f32 * 100.0).clamp(0.0, 100.0));
            SystemMetrics {
                cpu_percent: cpu.is_finite().then_some(cpu.clamp(0.0, 100.0)),
                ram_percent: ram,
                temperature_c: cpu_temperature(&self.components),
                app_cpu_percent: self.own_cpu_percent(),
                app_ram_percent: self.own_ram_percent(total),
            }
        }

        /// sysinfo gives a process's CPU as a share of ONE core (a busy process on 8 cores can
        /// read 800 %); divided by the core count it is on the machine-wide scale of `cpu_percent`.
        fn own_cpu_percent(&self) -> Option<f32> {
            let cores = self.sys.cpus().len().max(1) as f32;
            let procs: Vec<_> = self.own.iter().filter_map(|p| self.sys.process(*p)).collect();
            (!procs.is_empty()).then(|| {
                (procs.iter().map(|p| p.cpu_usage()).sum::<f32>() / cores).clamp(0.0, 100.0)
            })
        }

        /// Resident memory of the app + bridge, as a share of the machine's RAM.
        fn own_ram_percent(&self, total: u64) -> Option<f32> {
            let procs: Vec<_> = self.own.iter().filter_map(|p| self.sys.process(*p)).collect();
            (!procs.is_empty() && total > 0).then(|| {
                let rss: u64 = procs.iter().map(|p| p.memory()).sum();
                (rss as f32 / total as f32 * 100.0).clamp(0.0, 100.0)
            })
        }
    }

    #[cfg(target_os = "macos")]
    mod macos {
        /// Activity Monitor's "Memory Used" = App Memory + Wired + Compressed, where App Memory is
        /// the anonymous (internal) pages minus the purgeable ones. Cache (file-backed pages) is
        /// left out, as Activity Monitor leaves it out.
        #[allow(deprecated)] // libc points to the mach2 crate; one call, not worth a dependency
        pub fn used_bytes() -> Option<u64> {
            use std::sync::OnceLock;
            // mach_host_self() hands out a send right on every call: take it once.
            static HOST: OnceLock<libc::mach_port_t> = OnceLock::new();
            let host = *HOST.get_or_init(|| unsafe { libc::mach_host_self() });
            let mut vm: libc::vm_statistics64 = unsafe { std::mem::zeroed() };
            let mut count = libc::HOST_VM_INFO64_COUNT;
            let kr = unsafe {
                libc::host_statistics64(
                    host,
                    libc::HOST_VM_INFO64,
                    &mut vm as *mut libc::vm_statistics64 as libc::host_info64_t,
                    &mut count,
                )
            };
            if kr != libc::KERN_SUCCESS {
                return None;
            }
            let page = unsafe { libc::vm_page_size } as u64;
            let app = (vm.internal_page_count as u64).saturating_sub(vm.purgeable_count as u64);
            let pages = app + vm.wire_count as u64 + vm.compressor_page_count as u64;
            Some(pages * page)
        }
    }

    /// Hottest sensor whose label names the CPU / SoC die (Apple Silicon: "PMU tdie…", Intel Macs:
    /// "CPU Proximity" / "CPU Die", Windows/Linux-style: "Package", "Core"). Anything else
    /// (battery, SSD, ambient) is not what "the machine's temperature" means here.
    fn cpu_temperature(components: &Components) -> Option<f32> {
        const CPU_LABELS: [&str; 6] = ["cpu", "tdie", "soc", "package", "core", "die"];
        components
            .iter()
            .filter(|c| {
                let label = c.label().to_ascii_lowercase();
                CPU_LABELS.iter().any(|k| label.contains(k))
            })
            .filter_map(|c| c.temperature())
            .filter(|t| (-40.0..=125.0).contains(t))
            .fold(None, |acc: Option<f32>, t| Some(acc.map_or(t, |a| a.max(t))))
    }
}

#[cfg(test)]
mod tests {
    use super::Sampler;

    // Runs on whatever host builds the bridge: Linux (/proc) or a desktop (sysinfo). CPU and RAM
    // must come back on every host we ship to; the temperature may legitimately be None.
    #[test]
    fn the_host_reports_cpu_and_ram() {
        let mut s = Sampler::new();
        std::thread::sleep(std::time::Duration::from_millis(300));
        let m = s.sample();
        eprintln!("host metrics: {m:?}");
        let cpu = m.cpu_percent.expect("no CPU %");
        let ram = m.ram_percent.expect("no RAM %");
        assert!((0.0..=100.0).contains(&cpu), "cpu {cpu}");
        assert!(ram > 0.0 && ram <= 100.0, "ram {ram}");
        if let Some(t) = m.temperature_c {
            assert!((-40.0..=125.0).contains(&t), "temp {t}");
        }
    }
}
