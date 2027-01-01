fn main() {
    let schemas = [
        "ra2yrproto/core.proto",
        "ra2yrproto/commands_yr.proto",
        "ra2yrproto/ra2yr.proto",
    ];
    for schema in &schemas {
        println!("cargo:rerun-if-changed={schema}");
    }
    println!("cargo:rerun-if-env-changed=PROTOC");
    println!("cargo:rerun-if-env-changed=PROTOC_INCLUDE");
    prost_build::Config::new()
        .enable_type_names()
        .compile_protos(&schemas, &["."])
        .unwrap();
    println!("cargo:rerun-if-changed=ra2yrproto");
}
