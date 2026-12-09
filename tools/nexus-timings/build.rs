// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Compile only the TimingController + AudioGraphController slices we call.
// protoc is vendored so the build needs nothing on PATH (VPS container stays minimal).
fn main() {
    let protoc = protoc_bin_vendored::protoc_bin_path().expect("vendored protoc");
    std::env::set_var("PROTOC", protoc);

    tonic_build::configure()
        .build_server(false)
        .compile_protos(&["proto/sushi_rpc.proto"], &["proto"])
        .expect("compile sushi_rpc.proto");

    println!("cargo:rerun-if-changed=proto/sushi_rpc.proto");
}
