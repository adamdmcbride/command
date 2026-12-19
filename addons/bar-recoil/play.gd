extends SceneTree
## Enter the installed native Command deck through its normal stock player UI.

func _initialize() -> void:
	open_multiplayer.call_deferred()

func signal_startup(result: Dictionary) -> void:
	var path := OS.get_environment("CES_BAR_STARTUP")
	var file := FileAccess.open(path + ".partial", FileAccess.WRITE)
	if file != null:
		file.store_string(JSON.stringify(result))
		file.close()
		DirAccess.rename_absolute(path + ".partial", path)
	if not result.ok:
		quit(1)

func open_multiplayer() -> void:
	if not ClassDB.class_has_method("BarRecoilWatch", "submit_order"):
		signal_startup({"ok": false, "error": "This native Command build lacks the Recoil player transport."})
		return
	if change_scene_to_file("res://deck/bridge/client/command_game_v1.tscn") != OK:
		signal_startup({"ok": false, "error": "The configured project has no playable Command deck."})
		return
	await scene_changed
	var game = current_scene
	if not game.has_method("_open_net"):
		signal_startup({"ok": false, "error": "The configured deck has no multiplayer menu."})
		return
	game.name = "CommandGame"
	game._open_net()
	var menu = game.net_menu
	if menu == null or not menu.has_method("join_stock_player"):
		signal_startup({"ok": false, "error": "The configured deck lacks the stock BAR player menu."})
		return
	menu._server_type.select(1)
	menu._server_type.item_selected.emit(1)
	var host := OS.get_environment("CES_BAR_HOST")
	if host.is_empty():
		signal_startup({"ok": true, "state": "menu"})
		return
	menu._name_box.text = OS.get_environment("CES_BAR_PLAYER")
	menu._address.text = host
	menu._join_port.text = OS.get_environment("CES_BAR_PORT")
	menu.join()
	if menu._recoil_watch == null:
		signal_startup({"ok": false, "error": menu._note.text})
		return
	signal_startup({"ok": true, "state": "joining", "player": menu._name_box.text, "work_dir": menu._recoil_watch.work_dir})
