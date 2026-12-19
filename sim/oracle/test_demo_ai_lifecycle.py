import unittest

from demo import DemoError, decode, initial_skirmish_ais


class SkirmishAITest(unittest.TestCase):
    def test_ordered_lifecycle_packets(self):
        self.assertEqual(decode(bytes.fromhex("46070003017800")), ["ai_created", 0, 3, 1, "x"])
        self.assertEqual(decode(bytes.fromhex("4700033c")), ["ai_state", 0, 3, 60])
        for raw in ("46080003017800", "460600030178", "470003", "4700033c00"):
            with self.subTest(raw=raw), self.assertRaises(DemoError):
                decode(bytes.fromhex(raw))

    def test_script_ids_names_and_hosts(self):
        players = [(0, {"name": "Bot"}), (1, {"name": "One"})]
        teams = [(0, {}), (1, {})]
        ais = [(2, dict(host=1, team=1, shortname="Bot")),
               (6, dict(host=0, team=1, shortname="SimpleAI", name="Bot")),
               (17, dict(host=0, team=0, shortname="Bot"))]
        self.assertEqual(initial_skirmish_ais(ais, players, teams, {"SimpleAI"}), [
            dict(id=0, team=1, host=1, name="Bot_0", luaAI=""),
            dict(id=1, team=1, host=0, name="Bot_1", luaAI="SimpleAI"),
            dict(id=2, team=0, host=0, name="Bot_2", luaAI="")])
        with self.assertRaises(DemoError):
            initial_skirmish_ais([(0, dict(host=4, team=0, shortname="Bot"))], players, teams, set())


if __name__ == "__main__":
    unittest.main()
