// SPDX-License-Identifier: PolyForm-Shield-1.0.0
//! nexus-timings — one-shot RT headroom probe for Sushi.
//!
//! Sushi's TimingController reports, per engine-thread (= per RT core) and per
//! processor, the audio-block processing time as a **fraction of the chunk
//! budget** (average / min / max). The worst-case per-core `max` is the number
//! that decides whether a config seals: keep every core's max comfortably under
//! ~0.7 and you have headroom; counting rare underruns can't see that margin.
//!
//! Usage:
//!   nexus-timings report [--secs N] [--period P --rate R]   # enable+reset, wait, dump
//!   nexus-timings dump   [--period P --rate R]              # dump current stats
//!   nexus-timings enable | disable | reset
//!
//! SUSHI_ADDR (default 127.0.0.1:51051) selects the gRPC endpoint.
//! --period/--rate (e.g. --period 32 --rate 48000) add a µs column.

use std::collections::HashMap;
use std::env;
use std::time::Duration;

pub mod sushi_rpc {
    tonic::include_proto!("sushi_rpc");
}

use sushi_rpc::audio_graph_controller_client::AudioGraphControllerClient;
use sushi_rpc::timing_controller_client::TimingControllerClient;
use sushi_rpc::{GenericBoolValue, GenericVoidValue, ProcessorIdentifier};

type Chan = tonic::transport::Channel;

#[tokio::main(flavor = "current_thread")]
async fn main() -> Result<(), Box<dyn std::error::Error>> {
    let args: Vec<String> = env::args().collect();
    let cmd = args.get(1).map(String::as_str).unwrap_or("report");

    let addr = env::var("SUSHI_ADDR").unwrap_or_else(|_| "127.0.0.1:51051".into());
    let endpoint = if addr.starts_with("http") { addr } else { format!("http://{addr}") };

    let secs: u64 = flag(&args, "--secs").and_then(|v| v.parse().ok()).unwrap_or(20);
    let budget_us = match (flag(&args, "--period"), flag(&args, "--rate")) {
        (Some(p), Some(r)) => {
            let p: f64 = p.parse()?;
            let r: f64 = r.parse()?;
            Some(p / r * 1.0e6)
        }
        _ => None,
    };

    let channel = Chan::from_shared(endpoint.clone())?.connect().await?;
    let mut timing = TimingControllerClient::new(channel.clone());
    let mut graph = AudioGraphControllerClient::new(channel);

    match cmd {
        "enable" => {
            timing.set_timings_enabled(GenericBoolValue { value: true }).await?;
            println!("timings enabled");
        }
        "disable" => {
            timing.set_timings_enabled(GenericBoolValue { value: false }).await?;
            println!("timings disabled");
        }
        "reset" => {
            timing.reset_all_timings(GenericVoidValue {}).await?;
            println!("timings reset");
        }
        "dump" => dump(&mut timing, &mut graph, budget_us).await?,
        "report" => {
            timing.set_timings_enabled(GenericBoolValue { value: true }).await?;
            timing.reset_all_timings(GenericVoidValue {}).await?;
            eprintln!("collecting {secs}s @ {endpoint} ...");
            tokio::time::sleep(Duration::from_secs(secs)).await;
            dump(&mut timing, &mut graph, budget_us).await?;
        }
        other => {
            eprintln!(
                "unknown command {other:?}\n\
                 usage: nexus-timings [report|dump|enable|disable|reset] [--secs N] [--period P --rate R]"
            );
            std::process::exit(2);
        }
    }
    Ok(())
}

fn flag(args: &[String], name: &str) -> Option<String> {
    args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).cloned()
}

fn us(frac: f32, budget_us: Option<f64>) -> serde_json::Value {
    match budget_us {
        Some(b) => serde_json::json!((frac as f64 * b * 100.0).round() / 100.0),
        None => serde_json::Value::Null,
    }
}

async fn dump(
    timing: &mut TimingControllerClient<Chan>,
    graph: &mut AudioGraphControllerClient<Chan>,
    budget_us: Option<f64>,
) -> Result<(), Box<dyn std::error::Error>> {
    // id -> processor name
    let procs = graph.get_all_processors(GenericVoidValue {}).await?.into_inner();
    let pname: HashMap<i32, String> =
        procs.processors.iter().map(|p| (p.id, p.name.clone())).collect();

    let tracks = graph.get_all_tracks(GenericVoidValue {}).await?.into_inner();
    let engine = timing.get_engine_timings(GenericVoidValue {}).await?.into_inner();

    // Per-processor timing, tagged with its track + thread.
    let mut all_procs: Vec<serde_json::Value> = Vec::new();
    let mut cores: Vec<serde_json::Value> = Vec::new();

    for t in &tracks.tracks {
        let mut tprocs: Vec<serde_json::Value> = Vec::new();
        for pid in &t.processors {
            let tr = timing
                .get_processor_timings(ProcessorIdentifier { id: pid.id })
                .await?
                .into_inner();
            let tm = tr.timings.unwrap_or_default();
            let name = pname.get(&pid.id).cloned().unwrap_or_else(|| format!("#{}", pid.id));
            let entry = serde_json::json!({
                "name": name,
                "track": t.name,
                "thread": t.thread,
                "avg": tm.average,
                "max": tm.max,
                "max_us": us(tm.max, budget_us),
            });
            tprocs.push(entry.clone());
            all_procs.push(entry);
        }
        tprocs.sort_by(|a, b| fmax(b).partial_cmp(&fmax(a)).unwrap());
        // engine.threads is indexed by sushi worker-thread id == track.thread
        let eng = engine.threads.get(t.thread as usize);
        cores.push(serde_json::json!({
            "thread": t.thread,
            "track": t.name,
            "engine_thread_max": eng.map(|e| e.max),
            "engine_thread_max_us": eng.map(|e| us(e.max, budget_us)).unwrap_or(serde_json::Value::Null),
            "processors": tprocs,
        }));
    }

    // Per-core engine worst-case (the headroom number), one row per RT thread.
    let per_core: Vec<serde_json::Value> = engine
        .threads
        .iter()
        .enumerate()
        .map(|(i, e)| {
            serde_json::json!({
                "thread": i,
                "avg": e.average,
                "max": e.max,
                "max_pct": ((e.max as f64) * 1000.0).round() / 10.0,
                "max_us": us(e.max, budget_us),
            })
        })
        .collect();

    all_procs.sort_by(|a, b| fmax(b).partial_cmp(&fmax(a)).unwrap());
    all_procs.truncate(20);

    let out = serde_json::json!({
        "budget_us": budget_us,
        "engine_main": { "avg": engine.main.as_ref().map(|m| m.average), "max": engine.main.as_ref().map(|m| m.max) },
        "per_core_worst_case": per_core,
        "top_processors_by_max": all_procs,
        "tracks": cores,
    });
    println!("{}", serde_json::to_string_pretty(&out)?);
    Ok(())
}

fn fmax(v: &serde_json::Value) -> f64 {
    v.get("max").and_then(|m| m.as_f64()).unwrap_or(0.0)
}
