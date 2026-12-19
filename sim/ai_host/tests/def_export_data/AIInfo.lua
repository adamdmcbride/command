-- BarsimDefExport (sim/ai_host/tests/def_export_ai.cpp): writes Recoil's answers to
-- every definition entry of the AI interface to the file its option "out" names.
local infos = {
	{ key = 'shortName',          value = 'BarsimDefExport', desc = 'machine conform name.' },
	{ key = 'version',            value = '1',               desc = 'version' },
	{ key = 'name',               value = 'Command Engine definition export' },
	{ key = 'description',        value = 'Writes the AI interface definition answers; plays nothing.' },
	{ key = 'loadSupported',      value = 'no' },
	{ key = 'interfaceShortName', value = 'C',   desc = 'AI Interface name' },
	{ key = 'interfaceVersion',   value = '0.1', desc = 'AI Interface version' },
}
return infos
