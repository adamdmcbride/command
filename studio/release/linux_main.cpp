// Only the authoring executable is linked with --wrap=main. Exports keep
// Godot's original entry point, with no CLI or MCP dispatch.
extern "C" int command_tools();
extern "C" int __real_main(int, char **);

extern "C" int __wrap_main(int argc, char **argv) {
    const int result = command_tools();
    return result < 0 ? __real_main(argc, argv) : result;
}
