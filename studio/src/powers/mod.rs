//! Powers and buffs: what a thing can do (a dash, a spell), the numbers it has (health, mana), and what changes those for a while.
//! How a power goes from ready to active to cooling is learnt from godot-gameplay-abilities (MIT). Time goes in the game's steps.
mod c;

use serde_json::{json, Map, Value};
use std::collections::BTreeMap;

/// A number a thing has: from 0 to `most`, gaining so much a second.
#[derive(Clone)]
struct Number {
    at: f64,
    most: f64,
    gains: f64,
}
#[derive(Clone)]
struct Power {
    cost: Vec<(String, f64)>,
    lasts: f64,
    cools: f64,
    buffs: Vec<String>,
}
#[derive(Clone)]
struct Buff {
    number: String,
    add: f64,
    times: f64,
    gains: f64,
    /// None: until it is ended.
    lasts: Option<f64>,
    stacks: bool,
}
#[derive(Clone, Copy, PartialEq)]
enum Is {
    Ready,
    Active(f64),
    Cooling(f64),
    Blocked,
}
#[derive(Clone, Default)]
struct Thing {
    numbers: BTreeMap<String, Number>,
    powers: BTreeMap<String, Is>,
    /// Buffs on it, the oldest first, and how long each has left.
    buffs: Vec<(String, Option<f64>)>,
    /// What began (true) and ended that the game has not been told.
    told: Vec<(String, bool)>,
}
#[derive(Clone, Default)]
pub struct Powers {
    powers: BTreeMap<String, Power>,
    buffs: BTreeMap<String, Buff>,
    things: BTreeMap<u32, Thing>,
    next: u32,
}

type Done<T> = Result<T, String>;

fn map<'a>(of: &'a Value, what: &str) -> Done<Option<&'a Map<String, Value>>> {
    match of {
        Value::Null => Ok(None),
        Value::Object(map) => Ok(Some(map)),
        _ => Err(format!("{what} is {{name: ...}}")),
    }
}
fn number(of: &Value, name: &str, what: &str) -> Done<Option<f64>> {
    match &of[name] {
        Value::Null => Ok(None),
        value => value.as_f64().map(Some).ok_or(format!("{what}: {name} is a number")),
    }
}
fn word(of: &Value, what: &str) -> Done<String> {
    of.as_str().map(str::to_string).ok_or(format!("{what} is a name"))
}
fn words(of: &Value, what: &str) -> Done<Vec<String>> {
    of.as_array().map_or(Ok(Vec::new()), |all| all.iter().map(|one| word(one, what)).collect())
}
fn only(of: &Value, what: &str, known: &[&str]) -> Done<()> {
    match map(of, what)?.and_then(|all| all.keys().find(|key| !known.contains(&key.as_str()))) {
        Some(key) => Err(format!("{what} has no {key}; it can have {}", known.join(", "))),
        None => Ok(()),
    }
}
fn known<T>(all: &BTreeMap<String, T>, name: &str, what: &str) -> Done<()> {
    if all.contains_key(name) {
        return Ok(());
    }
    let have = all.keys().map(String::as_str).collect::<Vec<_>>().join(", ");
    Err(format!("no {what} named {name}; {}", if have.is_empty() { "there are none".into() } else { format!("there are {have}") }))
}

impl Number {
    fn change(&mut self, by: f64) {
        self.at = (self.at + by).clamp(0.0, self.most);
    }
}
/// Takes a step off what is left; over when nearer to the end than to another step, so that 3 seconds are 180 steps.
fn wear(left: &mut f64, seconds: f64) -> bool {
    *left -= seconds;
    *left <= seconds * 0.5
}

impl Powers {
    /// {powers: {dash: {cost: {mana: 10}, lasts, cools, buffs: [...]}}, buffs: {slow: {number, add, times, gains, lasts, stacks}}}
    pub fn define(&mut self, of: &Value) -> Done<()> {
        let (mut powers, mut buffs) = (BTreeMap::new(), BTreeMap::new());
        for (name, one) in map(&of["buffs"], "buffs")?.into_iter().flatten() {
            let what = format!("buff {name}");
            only(one, &what, &["number", "add", "times", "gains", "lasts", "stacks"])?;
            buffs.insert(name.clone(), Buff {
                number: word(&one["number"], &format!("{what}: number"))?,
                add: number(one, "add", &what)?.unwrap_or(0.0),
                times: number(one, "times", &what)?.unwrap_or(1.0),
                gains: number(one, "gains", &what)?.unwrap_or(0.0),
                lasts: number(one, "lasts", &what)?,
                stacks: one["stacks"].as_bool().unwrap_or(false),
            });
        }
        for (name, one) in map(&of["powers"], "powers")?.into_iter().flatten() {
            let what = format!("power {name}");
            only(one, &what, &["cost", "lasts", "cools", "buffs"])?;
            let mut cost = Vec::new();
            for (of, much) in map(&one["cost"], &format!("{what}: cost"))?.into_iter().flatten() {
                cost.push((of.clone(), much.as_f64().ok_or(format!("{what}: a cost is {{number's name: how much}}"))?));
            }
            let power = Power {
                cost,
                lasts: number(one, "lasts", &what)?.unwrap_or(0.0),
                cools: number(one, "cools", &what)?.unwrap_or(0.0),
                buffs: words(&one["buffs"], &format!("{what}: a buff"))?,
            };
            for buff in &power.buffs {
                known(&buffs, buff, "buff").map_err(|error| format!("{what}: {error}"))?;
            }
            powers.insert(name.clone(), power);
        }
        (self.powers, self.buffs) = (powers, buffs);
        Ok(())
    }

    /// {numbers: {health: 100, mana: {at, most, gains}}, powers: [names]}, or what `save` gave.
    pub fn add(&mut self, of: &Value) -> Done<u32> {
        let mut thing = Thing::default();
        for (name, one) in map(&of["numbers"], "numbers")?.into_iter().flatten() {
            let what = format!("number {name}");
            let value = if let Some(full) = one.as_f64() {
                Number { at: full, most: full, gains: 0.0 }
            } else {
                only(one, &what, &["at", "most", "gains"])?;
                let (at, most) = (number(one, "at", &what)?, number(one, "most", &what)?);
                let most = most.or(at).ok_or(format!("{what} is a number, or {{at, most, gains}}"))?;
                Number { at: at.unwrap_or(most), most, gains: number(one, "gains", &what)?.unwrap_or(0.0) }
            };
            if value.most < 0.0 || value.at < 0.0 {
                return Err(format!("{what} goes from 0 up"));
            }
            thing.numbers.insert(name.clone(), value);
        }
        if let Value::Array(_) = &of["powers"] {
            for name in words(&of["powers"], "a thing's power")? {
                thing.powers.insert(name, Is::Ready);
            }
        } else {
            for (name, one) in map(&of["powers"], "a thing's powers")?.into_iter().flatten() {
                let is = match (one["active"].as_f64(), one["cooling"].as_f64(), one["blocked"].as_bool()) {
                    (Some(left), ..) => Is::Active(left),
                    (_, Some(left), _) => Is::Cooling(left),
                    (_, _, Some(true)) => Is::Blocked,
                    _ => Is::Ready,
                };
                thing.powers.insert(name.clone(), is);
            }
        }
        for name in thing.powers.keys() {
            known(&self.powers, name, "power")?;
            for (of, _) in &self.powers[name].cost {
                known(&thing.numbers, of, "number").map_err(|error| format!("power {name} costs {of}: {error}"))?;
            }
        }
        for one in of["buffs"].as_array().into_iter().flatten() {
            let name = word(&one[0], "a thing's buff")?;
            known(&self.buffs, &name, "buff")?;
            thing.buffs.push((name, one[1].as_f64()));
        }
        for one in of["told"].as_array().into_iter().flatten() {
            thing.told.push((word(&one[0], "a power")?, one[1].as_bool().unwrap_or(false)));
        }
        self.next += 1;
        self.things.insert(self.next, thing);
        Ok(self.next)
    }
    pub fn remove(&mut self, id: u32) {
        self.things.remove(&id);
    }
    fn thing(&mut self, id: u32) -> Done<&mut Thing> {
        self.things.get_mut(&id).ok_or("no such thing".into())
    }

    /// All of a thing, to go on from with `add`.
    pub fn save(&self, id: u32) -> Done<Value> {
        let thing = self.things.get(&id).ok_or("no such thing")?;
        let mut numbers = Map::new();
        for (name, one) in &thing.numbers {
            numbers.insert(name.clone(), json!({"at": one.at, "most": one.most, "gains": one.gains}));
        }
        let mut powers = Map::new();
        for (name, is) in &thing.powers {
            powers.insert(name.clone(), match is {
                Is::Ready => json!({}),
                Is::Active(left) => json!({"active": left}),
                Is::Cooling(left) => json!({"cooling": left}),
                Is::Blocked => json!({"blocked": true}),
            });
        }
        Ok(json!({"numbers": numbers, "powers": powers, "buffs": thing.buffs, "told": thing.told}))
    }

    /// Whether it began: not when it is active, cooling or blocked, or the thing cannot pay.
    pub fn start(&mut self, id: u32, name: &str) -> Done<bool> {
        let thing = self.things.get_mut(&id).ok_or("no such thing")?;
        known(&thing.powers, name, "power here")?;
        let power = &self.powers[name];
        if thing.powers[name] != Is::Ready || power.cost.iter().any(|(of, much)| thing.numbers[of].at < *much) {
            return Ok(false);
        }
        for (of, much) in &power.cost {
            if let Some(number) = thing.numbers.get_mut(of) {
                number.change(-much);
            }
        }
        for name in &power.buffs {
            let buff = &self.buffs[name];
            thing.buff(name, buff.lasts.or(Some(power.lasts)), buff.stacks);
        }
        thing.told.push((name.into(), true));
        thing.powers.insert(name.into(), Is::Active(power.lasts));
        if power.lasts <= 0.0 {
            thing.end(name, power);
        }
        Ok(true)
    }
    /// Blocked, it cannot be used; what it was doing ends.
    pub fn block(&mut self, id: u32, name: &str, yes: bool) -> Done<()> {
        let thing = self.thing(id)?;
        known(&thing.powers, name, "power here")?;
        let was = thing.powers[name];
        if yes {
            if matches!(was, Is::Active(_)) {
                thing.told.push((name.into(), false));
            }
            thing.powers.insert(name.into(), Is::Blocked);
        } else if was == Is::Blocked {
            thing.powers.insert(name.into(), Is::Ready);
        }
        Ok(())
    }
    /// "ready", "short" (it cannot pay), "active", "cooling" or "blocked"; and the seconds until that is over.
    pub fn is(&mut self, id: u32, name: &str) -> Done<(&'static str, f64)> {
        let thing = self.things.get(&id).ok_or("no such thing")?;
        known(&thing.powers, name, "power here")?;
        Ok(match thing.powers[name] {
            Is::Ready if self.powers[name].cost.iter().any(|(of, much)| thing.numbers[of].at < *much) => ("short", 0.0),
            Is::Ready => ("ready", 0.0),
            Is::Active(left) => ("active", left),
            Is::Cooling(left) => ("cooling", left),
            Is::Blocked => ("blocked", 0.0),
        })
    }

    /// A number with the buffs on it.
    pub fn number(&self, id: u32, name: &str) -> Done<f64> {
        let thing = self.things.get(&id).ok_or("no such thing")?;
        known(&thing.numbers, name, "number here")?;
        let (mut add, mut times) = (0.0, 1.0);
        for buff in thing.buffs.iter().map(|(buff, _)| &self.buffs[buff]).filter(|buff| buff.number == name) {
            add += buff.add;
            times *= buff.times;
        }
        Ok((thing.numbers[name].at + add) * times)
    }
    /// Adds to a number itself, within its limits.
    pub fn change(&mut self, id: u32, name: &str, by: f64) -> Done<()> {
        let thing = self.thing(id)?;
        known(&thing.numbers, name, "number here")?;
        if !by.is_finite() {
            return Err(format!("{name} cannot change by {by}"));
        }
        if let Some(number) = thing.numbers.get_mut(name) {
            number.change(by);
        }
        Ok(())
    }
    /// For so many seconds (none given: as the buff says); 0 ends it.
    pub fn buff(&mut self, id: u32, name: &str, seconds: Option<f64>) -> Done<()> {
        known(&self.buffs, name, "buff")?;
        let (lasts, stacks) = (seconds.or(self.buffs[name].lasts), self.buffs[name].stacks);
        self.thing(id)?.buff(name, lasts, stacks);
        Ok(())
    }

    pub fn step(&mut self, seconds: f64) {
        for thing in self.things.values_mut() {
            for (name, number) in &mut thing.numbers {
                let gains: f64 = thing.buffs.iter().map(|(buff, _)| &self.buffs[buff]).filter(|buff| buff.number == *name).map(|buff| buff.gains).sum();
                number.change((number.gains + gains) * seconds);
            }
            thing.buffs.retain_mut(|(_, left)| !left.as_mut().is_some_and(|left| wear(left, seconds)));
            for name in thing.powers.keys().cloned().collect::<Vec<_>>() {
                match thing.powers[&name] {
                    Is::Active(mut left) => {
                        if wear(&mut left, seconds) {
                            thing.end(&name, &self.powers[&name]);
                        } else {
                            thing.powers.insert(name, Is::Active(left));
                        }
                    }
                    Is::Cooling(mut left) => {
                        let over = wear(&mut left, seconds);
                        thing.powers.insert(name, if over { Is::Ready } else { Is::Cooling(left) });
                    }
                    Is::Ready | Is::Blocked => {}
                }
            }
        }
    }
    /// The next power that began or ended: whose, which, and whether it began. Things in the order they came, each one's in turn.
    pub fn news(&mut self) -> Option<(u32, String, bool)> {
        let (id, thing) = self.things.iter_mut().find(|(_, thing)| !thing.told.is_empty())?;
        let (name, began) = thing.told.remove(0);
        Some((*id, name, began))
    }
}

impl Thing {
    fn end(&mut self, name: &str, power: &Power) {
        self.told.push((name.into(), false));
        self.powers.insert(name.into(), if power.cools > 0.0 { Is::Cooling(power.cools) } else { Is::Ready });
    }
    fn buff(&mut self, name: &str, lasts: Option<f64>, stacks: bool) {
        if lasts.is_some_and(|lasts| lasts <= 0.0) {
            self.buffs.retain(|(one, _)| one != name);
        } else if let Some((_, left)) = self.buffs.iter_mut().find(|(one, _)| one == name && !stacks) {
            *left = left.and_then(|left| lasts.map(|lasts| left.max(lasts)));
        } else {
            self.buffs.push((name.into(), lasts));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const DT: f64 = 1.0 / 60.0;

    fn mage() -> (Powers, u32) {
        let mut all = Powers::default();
        all.define(&json!({
            "buffs": {"swift": {"number": "speed", "times": 2}, "burn": {"number": "health", "gains": -6, "lasts": 2, "stacks": true}, "slow": {"number": "speed", "add": -1, "lasts": 3}},
            "powers": {"dash": {"cost": {"mana": 30}, "lasts": 0.5, "cools": 1, "buffs": ["swift"]}, "hit": {}},
        })).unwrap();
        let id = all.add(&json!({"numbers": {"health": 100, "speed": 4, "mana": {"at": 50, "most": 60, "gains": 1}}, "powers": ["dash", "hit"]})).unwrap();
        (all, id)
    }
    fn run(all: &mut Powers, steps: u32) {
        (0..steps).for_each(|_| all.step(DT));
    }

    #[test]
    fn a_power_goes_round() {
        let (mut all, id) = mage();
        assert!(all.start(id, "dash").unwrap());
        assert_eq!((all.number(id, "mana").unwrap(), all.number(id, "speed").unwrap()), (20.0, 8.0));
        assert!(!all.start(id, "dash").unwrap());
        assert_eq!(all.news(), Some((id, "dash".into(), true)));
        run(&mut all, 29);
        assert_eq!((all.is(id, "dash").unwrap().0, all.news()), ("active", None));
        run(&mut all, 1);
        assert_eq!((all.is(id, "dash").unwrap().0, all.news(), all.number(id, "speed").unwrap()), ("cooling", Some((id, "dash".into(), false)), 4.0));
        run(&mut all, 59);
        assert_eq!(all.is(id, "dash").unwrap().0, "cooling");
        run(&mut all, 1);
        assert_eq!(all.is(id, "dash").unwrap().0, "short");
        all.change(id, "mana", 1000.0).unwrap();
        assert_eq!((all.is(id, "dash").unwrap().0, all.number(id, "mana").unwrap()), ("ready", 60.0));
        assert!(all.start(id, "hit").unwrap());
        assert_eq!((all.news(), all.news(), all.news()), (Some((id, "hit".into(), true)), Some((id, "hit".into(), false)), None));
        all.start(id, "dash").unwrap();
        all.block(id, "dash", true).unwrap();
        assert!(!all.start(id, "dash").unwrap());
        all.block(id, "dash", false).unwrap();
        assert_eq!(all.is(id, "dash").unwrap().0, "ready");
    }

    #[test]
    fn buffs_stack_or_start_again() {
        let (mut all, id) = mage();
        for name in ["burn", "burn", "slow", "slow"] {
            all.buff(id, name, None).unwrap();
        }
        assert_eq!(all.number(id, "speed").unwrap(), 3.0);
        run(&mut all, 120);
        assert!((all.number(id, "health").unwrap() - 76.0).abs() < 1e-9);
        run(&mut all, 59);
        assert!((all.number(id, "health").unwrap() - 76.0).abs() < 1e-9);
        assert_eq!(all.number(id, "speed").unwrap(), 3.0);
        run(&mut all, 1);
        assert_eq!(all.number(id, "speed").unwrap(), 4.0);
        all.buff(id, "slow", Some(9.0)).unwrap();
        all.buff(id, "slow", Some(0.0)).unwrap();
        assert_eq!(all.number(id, "speed").unwrap(), 4.0);
    }

    #[test]
    fn a_save_goes_on_the_same() {
        let (mut all, id) = mage();
        all.start(id, "dash").unwrap();
        all.buff(id, "burn", None).unwrap();
        for _ in 0..140 {
            all.step(DT);
            let text = all.save(id).unwrap().to_string();
            let other = all.add(&serde_json::from_str(&text).unwrap()).unwrap();
            for _ in 0..7 {
                all.step(DT);
                assert_eq!(all.save(id).unwrap(), all.save(other).unwrap());
            }
            all.remove(other);
        }
    }

    #[test]
    fn faults_are_told() {
        let (mut all, id) = mage();
        assert!(all.start(id, "fly").unwrap_err().contains("dash, hit"));
        assert!(all.change(id, "gold", 1.0).unwrap_err().contains("health, mana, speed"));
        assert!(all.add(&json!({"powers": ["dash"]})).unwrap_err().contains("dash costs mana"));
        assert!(all.define(&json!({"buffs": {"x": {"number": "a", "time": 2}}})).unwrap_err().contains("has no time"));
        assert!(all.define(&json!({"powers": {"x": {"buffs": ["y"]}}})).unwrap_err().contains("power x"));
        assert!(all.start(id, "dash").unwrap(), "what was defined still is");
    }
}
