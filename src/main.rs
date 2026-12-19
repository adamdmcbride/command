fn main() {
    std::process::exit(command::tools::main().unwrap_or_else(|| command::tools::help(None)));
}
