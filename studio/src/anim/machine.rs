//! What a character does and when, read from text. How to write it: README.md; an example: states.txt.
use super::clip::Clip;
use super::Skeleton;

/// The states for what `body::moves` makes.
pub fn usual(walk: f32, run: f32) -> String {
    let at = |x: f32, name: &str| (format!("{name}="), x.to_string());
    [at(walk, "WALK"), at(run, "RUN"), at(walk * -0.8, "BACK"), at(walk * -0.7, "LEFT"), at(walk * 0.7, "RIGHT")].iter()
        .fold(include_str!("states.txt").to_string(), |text, (name, x)| text.replace(name, x))
}

/// Values the engine sets itself; a game sets any others it names.
pub const OWN: [&str; 7] = ["speed", "ahead", "side", "up", "floor", "time", "done"];
pub const SPEED: usize = 0;
pub const AHEAD: usize = 1;
pub const SIDE: usize = 2;
pub const RISE: usize = 3;
pub const FLOOR: usize = 4;
pub const TIME: usize = 5;
pub const DONE: usize = 6;

/// At most so many clips in a state.
pub const MOST: usize = 8;

#[derive(Clone, Debug)]
pub struct State {
    pub name: String,
    pub by: Vec<usize>,
    /// A clip's number, and for which values it is.
    pub clips: Vec<(usize, [f32; 2])>,
    pub once: bool,
    /// Recordings that its steps are picked from, close to the eye.
    pub picks: Vec<usize>,
}

#[derive(Clone, Debug)]
pub struct Test {
    value: usize,
    /// '<', '>', '+' (it holds) or '-' (it does not).
    how: char,
    than: f32,
}

#[derive(Clone, Debug)]
pub struct Rule {
    /// None: any.
    pub from: Option<usize>,
    pub to: usize,
    pub tests: Vec<Test>,
    pub fade: f32,
}

/// A clip laid over whatever the state plays.
#[derive(Clone, Debug)]
pub struct Over {
    pub clip: usize,
    pub by: usize,
    pub mask: Option<Vec<f32>>,
    pub add: bool,
}

#[derive(Clone, Debug, Default)]
pub struct Machine {
    pub values: Vec<String>,
    pub states: Vec<State>,
    pub rules: Vec<Rule>,
    pub overs: Vec<Over>,
}

impl Machine {
    pub fn read(text: &str, clips: &[Clip], skeleton: &Skeleton) -> Result<Machine, String> {
        let mut machine = Machine { values: OWN.map(String::from).into(), ..Machine::default() };
        // the states first: a rule may come before what it names
        for (number, line) in text.lines().enumerate() {
            let words: Vec<&str> = line.split('#').next().unwrap_or("").split_whitespace().collect();
            if let ["state", name] = words[..] {
                if machine.state(name).is_some() || name == "any" {
                    return Err(format!("line {}: a state is named {name} already", number + 1));
                }
                machine.states.push(State { name: name.into(), by: Vec::new(), clips: Vec::new(), once: false, picks: Vec::new() });
            }
        }
        let mut now = None;
        for (number, line) in text.lines().enumerate() {
            let words: Vec<&str> = line.split('#').next().unwrap_or("").split_whitespace().collect();
            machine.line(&words, &mut now, clips, skeleton).map_err(|wrong| format!("line {}: {wrong}", number + 1))?;
        }
        if machine.states.is_empty() {
            return Err("no states: write one as `state idle`, then `clip idle` below it".into());
        }
        for state in &mut machine.states {
            match (state.clips.len(), state.by.len()) {
                (0, _) => return Err(format!("state {} has no clip", state.name)),
                (1, _) => state.by.clear(),
                (MOST.., _) if state.clips.len() > MOST => return Err(format!("state {} has more than {MOST} clips", state.name)),
                (_, 0) => return Err(format!("state {} has several clips: say by what they blend, as `by speed` or `by side ahead`", state.name)),
                _ => {}
            }
        }
        Ok(machine)
    }

    pub fn state(&self, name: &str) -> Option<usize> {
        self.states.iter().position(|state| state.name == name)
    }

    pub fn value(&self, name: &str) -> Option<usize> {
        self.values.iter().position(|value| value == name)
    }

    fn name(&mut self, name: &str) -> Result<usize, String> {
        if !name.starts_with(|c: char| c.is_alphabetic()) {
            return Err(format!("{name} is no name for a value"));
        }
        Ok(self.value(name).unwrap_or_else(|| {
            self.values.push(name.into());
            self.values.len() - 1
        }))
    }

    fn line(&mut self, words: &[&str], now: &mut Option<usize>, clips: &[Clip], skeleton: &Skeleton) -> Result<(), String> {
        let clip = |name: &str| clips.iter().position(|clip| clip.name == name).ok_or_else(|| {
            format!("no clip {name}; there are {}", clips.iter().map(|clip| clip.name.as_str()).filter(|name| !name.starts_with("recorded ")).collect::<Vec<_>>().join(", "))
        });
        match words {
            [] => {}
            ["state", name] => *now = self.state(name),
            ["clip", name, rest @ ..] => {
                let state = now.ok_or("a clip goes below a state")?;
                let mut at = [0.0; 2];
                match rest {
                    [] => {}
                    ["once"] => self.states[state].once = true,
                    ["at", places @ ..] if matches!(places.len(), 1 | 2) => {
                        for (at, word) in at.iter_mut().zip(places.iter()) {
                            *at = number(word)?;
                        }
                    }
                    _ => return Err("write it as `clip NAME`, `clip NAME once` or `clip NAME at 0 1.4`".into()),
                }
                self.states[state].clips.push((clip(name)?, at));
            }
            ["pick", names @ ..] => {
                let state = now.ok_or("`pick` goes below a state")?;
                // none named: all that came with the body
                let all = (0..clips.len()).filter(|i| names.is_empty() && clips[*i].name.starts_with("recorded "));
                self.states[state].picks = names.iter().map(|name| clip(name)).chain(all.map(Ok)).collect::<Result<_, _>>()?;
                if let Some(short) = self.states[state].picks.iter().find(|i| clips[**i].loops) {
                    return Err(format!("clip {} loops: steps are picked from recordings that do not", clips[*short].name));
                }
            }
            ["by", names @ ..] if matches!(names.len(), 1 | 2) => {
                let state = now.ok_or("`by` goes below a state")?;
                self.states[state].by = names.iter().map(|name| self.name(name)).collect::<Result<_, _>>()?;
            }
            ["over", name, "by", value, rest @ ..] => {
                let (from, add) = match rest {
                    [] => (None, false),
                    ["add"] => (None, true),
                    ["from", bone] => (Some(bone), false),
                    ["from", bone, "add"] => (Some(bone), true),
                    _ => return Err("write it as `over CLIP by VALUE`, with `from BONE` and `add` after it if wanted".into()),
                };
                let mask = from.map(|bone| skeleton.find(bone).map(|i| skeleton.mask(i)).ok_or_else(|| format!("no bone {bone}"))).transpose()?;
                let over = Over { clip: clip(name)?, by: self.name(value)?, mask, add };
                self.overs.push(over);
            }
            ["go", from, to, "when", rest @ ..] => {
                let state = |name: &str| self.state(name).ok_or_else(|| format!("no state {name}"));
                let from = if *from == "any" { None } else { Some(state(from)?) };
                let to = state(to)?;
                let (rest, fade) = match rest {
                    [rest @ .., "fade", seconds] => (rest, number(seconds)?.max(0.0)),
                    _ => (rest, 0.2),
                };
                let mut tests = Vec::new();
                for test in rest.split(|word| *word == "and") {
                    let (name, how, than) = match test {
                        [name, how @ ("<" | ">"), than] => (name, how.chars().next().unwrap_or('>'), number(than)?),
                        ["not", name] => (name, '-', 0.0),
                        [name] => (name, '+', 0.0),
                        _ => return Err(format!("`{}` is no test: write `speed > 1`, `floor` or `not floor`, joined by `and`", test.join(" "))),
                    };
                    tests.push(Test { value: self.name(name)?, how, than });
                }
                self.rules.push(Rule { from, to, tests, fade });
            }
            _ => return Err(format!("`{}` is not understood: lines start with state, clip, by, pick, go ... when, or over ... by", words.join(" "))),
        }
        Ok(())
    }

    /// The first rule that holds.
    pub fn next(&self, state: usize, values: &[f32]) -> Option<&Rule> {
        self.rules.iter().find(|rule| rule.from.map_or(rule.to != state, |from| from == state) && rule.tests.iter().all(|test| {
            let x = values[test.value];
            match test.how {
                '<' => x < test.than,
                '>' => x > test.than,
                '+' => x != 0.0,
                _ => x == 0.0,
            }
        }))
    }

    /// Why a rule holds, in words, with the values as they are.
    pub fn why(&self, rule: &Rule, values: &[f32]) -> String {
        rule.tests.iter().map(|test| {
            let name = &self.values[test.value];
            match test.how {
                '+' => name.clone(),
                '-' => format!("not {name}"),
                how => format!("{name} {:.2} {how} {}", values[test.value], test.than),
            }
        }).collect::<Vec<_>>().join(" and ")
    }
}

impl State {
    /// How much of each of its clips, in all 1. (Gradient bands: R. S. Johansen, 2009.)
    pub fn blend(&self, values: &[f32]) -> [f32; MOST] {
        let mut weights = [0.0; MOST];
        let here: [f32; 2] = std::array::from_fn(|i| self.by.get(i).map_or(0.0, |value| values[*value]));
        let mut sum = 0.0;
        for (i, (_, p)) in self.clips.iter().enumerate() {
            let mut least: f32 = 1.0;
            for (j, (_, q)) in self.clips.iter().enumerate() {
                let way = [q[0] - p[0], q[1] - p[1]];
                let far = way[0] * way[0] + way[1] * way[1];
                if i != j && far > 1e-9 {
                    let along = (here[0] - p[0]) * way[0] + (here[1] - p[1]) * way[1];
                    least = least.min(1.0 - along / far);
                }
            }
            weights[i] = least.max(0.0);
            sum += weights[i];
        }
        if sum > 1e-6 {
            weights.iter_mut().for_each(|w| *w /= sum);
        } else {
            weights[0] = 1.0;
        }
        weights
    }
}

fn number(word: &str) -> Result<f32, String> {
    word.parse().ok().filter(|x: &f32| x.is_finite()).ok_or_else(|| format!("{word} is not a number"))
}
