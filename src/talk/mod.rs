//! Conversations in ink (https://github.com/inkle/ink), run by blade-ink-rs (Apache 2.0): its compiler and its player, for CommandTalk.
use bladeink::{story::Story, value_type::ValueType};
use bladeink_compiler::Compiler;

pub struct Talk {
    story: Option<Story>,
    said: String,
}

type Said = Result<String, String>;

fn told<T, E: std::fmt::Display>(of: Result<T, E>) -> Result<T, String> {
    of.map_err(|error| error.to_string())
}

/// What the player runs.
pub fn compiled(ink: &str) -> Said {
    told(Compiler::new().compile(ink))
}

impl Talk {
    /// Does one thing. A value is a letter for its kind, then itself: i5 f0.5 b1 stext.
    fn ask(&mut self, what: &str, a: &str, b: &str) -> Said {
        if what == "start" {
            self.story = None;
            let seed = b.parse::<i64>().unwrap_or(1) as i32;
            let made = compiled(a)?;
            self.story = Some(told(Story::new_with_seed(&made, seed))?);
            return Ok(String::new());
        }
        let story = self.story.as_mut().ok_or("start it first: talk.start(\"res://talk.ink\")")?;
        match what {
            "say" => {
                while story.can_continue() {
                    let line = told(story.cont())?;
                    if !line.trim().is_empty() {
                        return Ok(line.trim().to_string());
                    }
                }
                Ok(String::new())
            }
            "choices" => Ok(story.get_current_choices().iter().map(|choice| choice.text.trim().replace('\n', " ")).collect::<Vec<_>>().join("\n")),
            "tags" => Ok(told(story.get_current_tags())?.join("\n")),
            "choose" => {
                let many = story.get_current_choices().len();
                let which = a.parse().ok().filter(|which| *which < many).ok_or(format!("no choice {a}: there are {many}, from 0, once say() gives \"\""))?;
                told(story.choose_choice_index(which)).map(|_| String::new())
            }
            "go" => told(story.choose_path_string(a, true, None)).map(|_| String::new()),
            "value" => Ok(match story.get_variable(a) {
                None => String::new(),
                Some(ValueType::Bool(value)) => format!("b{}", value as u8),
                Some(ValueType::Int(value)) => format!("i{value}"),
                Some(ValueType::Float(value)) => format!("f{value}"),
                Some(value) => format!("s{}", told(value.coerce_to_string())?),
            }),
            "set" => {
                let text = b.get(1..).unwrap_or("");
                let value = match b.as_bytes().first() {
                    Some(b'b') => ValueType::Bool(text == "1"),
                    Some(b'i') => ValueType::Int(told(text.parse())?),
                    Some(b'f') => ValueType::Float(told(text.parse())?),
                    _ => ValueType::new(text),
                };
                told(story.set_variable(a, &value)).map(|_| String::new())
            }
            "save" => told(story.save_state()),
            "load" => told(story.load_state(a)).map(|_| String::new()),
            _ => Err(format!("cannot {what}")),
        }
    }
}

#[no_mangle]
pub extern "C" fn ct_new() -> *mut Talk {
    Box::into_raw(Box::new(Talk { story: None, said: String::new() }))
}
/// # Safety
/// `talk` is from ct_new, and is not used again.
#[no_mangle]
pub unsafe extern "C" fn ct_free(talk: *mut Talk) {
    drop(Box::from_raw(talk));
}
/// What was said, until the next call; `good` is whether it is an answer or what is wrong.
/// # Safety
/// `talk` is from ct_new; the texts are UTF-8 and as long as they say.
#[no_mangle]
pub unsafe extern "C" fn ct_ask(talk: *mut Talk, texts: *const [*const u8; 3], lengths: *const [usize; 3], good: *mut bool, length: *mut usize) -> *const u8 {
    let talk = &mut *talk;
    let text = |i: usize| match (*lengths)[i] {
        0 => "",
        many => std::str::from_utf8(std::slice::from_raw_parts((*texts)[i], many)).unwrap_or(""),
    };
    let answer = talk.ask(text(0), text(1), text(2));
    *good = answer.is_ok();
    talk.said = answer.unwrap_or_else(|wrong| wrong);
    *length = talk.said.len();
    talk.said.as_ptr()
}

#[cfg(test)]
mod tests {
    use super::*;

    const SMITH: &str = "VAR swords = 0\n-> smith\n=== smith ===\n{swords > 0: Back again?|What do you want?}\n* [A sword.] Here. #gives sword\n  ~ swords += 1\n  -> smith\n+ [Nothing.] -> END\n";

    #[test]
    fn a_smith() {
        let mut talk = Talk { story: None, said: String::new() };
        assert!(talk.ask("say", "", "").is_err());
        talk.ask("start", SMITH, "1").unwrap();
        assert_eq!(talk.ask("say", "", "").unwrap(), "What do you want?");
        assert_eq!(talk.ask("say", "", "").unwrap(), "");
        assert_eq!(talk.ask("choices", "", "").unwrap(), "A sword.\nNothing.");
        assert!(talk.ask("choose", "2", "").is_err());
        let saved = talk.ask("save", "", "").unwrap();
        talk.ask("choose", "0", "").unwrap();
        assert_eq!(talk.ask("say", "", "").unwrap(), "Here.");
        assert_eq!(talk.ask("tags", "", "").unwrap(), "gives sword");
        assert_eq!(talk.ask("say", "", "").unwrap(), "Back again?");
        assert_eq!(talk.ask("value", "swords", "").unwrap(), "i1");
        assert_eq!(talk.ask("value", "shields", "").unwrap(), "");
        talk.ask("load", &saved, "").unwrap();
        assert_eq!(talk.ask("value", "swords", "").unwrap(), "i0");
        talk.ask("set", "swords", "i7").unwrap();
        talk.ask("go", "smith", "").unwrap();
        assert_eq!(talk.ask("say", "", "").unwrap(), "Back again?");
        talk.ask("say", "", "").unwrap();
        talk.ask("choose", "1", "").unwrap();
        assert_eq!(talk.ask("say", "", "").unwrap(), "");
        assert_eq!(talk.ask("choices", "", "").unwrap(), "");
    }

    #[test]
    fn a_fault_says_where() {
        let mut talk = Talk { story: None, said: String::new() };
        let wrong = talk.ask("start", "Hello.\n-> nowhere\n", "1").unwrap_err();
        assert!(wrong.contains("nowhere"), "{wrong}");
    }
}
