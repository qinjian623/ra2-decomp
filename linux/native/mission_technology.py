# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional units and structures for the editable missions."""
from configparser import ConfigParser

# A campaign loads one set of rules, art and terrain for all chapters.
SITES = ("Revenue", "Clinic", "Garage")
REQUIRES = {"Kite": "Aircraft", "Pad": "Aircraft", "Fixer": "Engineers",
            "Dock": "Navy", "Launch": "Navy", "Ferry": "Navy", "Watch": "Defenses",
            **dict.fromkeys(SITES, "Sites")}
OPTIONS = frozenset(REQUIRES.values()) | {"Shields"}
PRODUCTION_EVENTS = {19: "BuildingTypes", 20: "VehicleTypes", 21: "InfantryTypes",
                     22: "AircraftTypes", 32: "BuildingTypes", 57: "BuildingTypes"}


class Technology:
    def __init__(self, root):
        self.root = root
        self.enabled = None
        self.water = {}
        self.sea_tiles = None
        self.type_ids = None
        self.audio_names = {}
        self.score_action = False

    @property
    def runtime_flags(self):
        # One temporary directory per campaign, even when only a later
        # chapter changes the music. Keep [Technology] identical across maps.
        return self.enabled | {"ScoreAction"} if self.score_action else self.enabled

    def audio_action(self, kind, code, target, label):
        if kind == 20:
            from trial_score import TRACKS
            # Convert the two public song IDs to fixed indices for the
            # trial player, independent of local music or interface language.
            tracks = [track.removesuffix(".WAV") for track in TRACKS]
            if code != "8" or target.upper() not in tracks:
                raise ValueError(f"{label} invalid music action: {target}")
            self.score_action = True
            return "0", str(tracks.index(target.upper()))

        # The engine resolves names through these generated catalogs even
        # when audio is muted. Never look in the user's installation here.
        if kind == 19:
            expected, filename, section = "7", "SOUNDMD.INI", "SoundList"
        else:
            expected, filename, section = "6", "EVAMD.INI", "DialogList"
        if kind not in self.audio_names:
            catalog = ConfigParser(interpolation=None)
            with (self.root / filename).open(encoding="ascii") as source:
                catalog.read_file(source)
            self.audio_names[kind] = {name.upper(): name for name in catalog[section].values()}
        name = self.audio_names[kind].get(target.upper())
        if code != expected or not name:
            raise ValueError(f"{label} invalid {section} action: {target}")
        return expected, name

    def production_id(self, event, name, label):
        # TEventClass reads a numeric ID in the relevant type list. Pad and
        # Dock change Watch's ID, so use this campaign's generated rules.
        if name in REQUIRES and REQUIRES[name] not in self.enabled:
            raise ValueError(f"{label} requires Technology/{REQUIRES[name]}=yes")
        if self.type_ids is None:
            rules = ConfigParser(interpolation=None)
            rules.read(self.root / "rulesmd.ini", encoding="ascii")
            self.type_ids = {(section, item): index for section in set(PRODUCTION_EVENTS.values())
                             if section in rules for index, item in rules[section].items()}
        section = PRODUCTION_EVENTS[event]
        if (section, name) not in self.type_ids:
            raise ValueError(f"{label} unknown {section} target: {name}")
        return self.type_ids[section, name]

    def configure(self, ini, *, shared=False):
        supplied = "Technology" in ini
        options = dict(ini["Technology"]) if supplied else {}
        ini.remove_section("Technology")
        for name, value in options.items():
            if name not in OPTIONS or value.lower() not in ("yes", "no"):
                raise ValueError(f"invalid Technology/{name}, expected yes or no")
        enabled = {key for key, value in options.items() if value.lower() == "yes"}
        if self.enabled is not None:
            if supplied and enabled != self.enabled:
                raise ValueError("missions in one campaign must share the same Technology settings")
            return
        if "Sites" in enabled and "Engineers" not in enabled:
            raise ValueError("Technology/Sites=yes requires Technology/Engineers=yes")
        self.enabled = enabled
        if not enabled:
            return

        if "Aircraft" in enabled:
            from trial_flight import aircraft_data
            aircraft_data(self.root)
        if "Navy" in enabled:
            from trial_naval import fleet_data, water
            fleet_data(self.root)
            if shared or "Battlefield" not in ini:
                # Keep both scouts and the ore in a newly exported mission on land.
                self.water = {(x, y): 0 for x in range(19, 31) for y in range(12, 23)
                              if 33 <= x + y <= 50 and 4 <= x - y <= 15}
                self.sea_tiles = water(self.root, sea=self.water, shared=shared)
        if "Engineers" in enabled:
            from trial_engineer import engineer_fixtures
            engineer_fixtures(self.root, battle=True)
        if "Shields" in enabled:
            from trial_shields import shields
            shields(self.root)
        if "Defenses" in enabled:
            from trial_defense import defenses
            defenses(self.root)
        if "Sites" in enabled:
            import trial_sites
            trial_sites.install(self.root)
        if enabled - {"Shields"}:
            from trial_sidebar import icons
            icons(self.root, "Engineers" in enabled)
