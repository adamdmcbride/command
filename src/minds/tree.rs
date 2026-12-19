//! Behaviour trees, from text: a line for each thing to try, and what is in it set further right.
use super::{words, Value};

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Is {
    Yes,
    Same,
    Not,
    Less,
    More,
    AtMost,
    AtLeast,
}

/// A part of a line that stands for a value: the value, or the fact by that name.
#[derive(Clone, Debug, PartialEq)]
pub enum Word {
    Plain(Value),
    Fact(String),
}

#[derive(Clone, Debug, PartialEq)]
pub enum Kind {
    /// Tries each from the top until one works.
    First,
    /// Does each from the top until one fails.
    All,
    /// Only if a fact is so. `not` turns it round.
    If { not: bool, fact: String, is: Is, than: Word },
    /// The game does it, and says when it is done.
    Do { name: String, with: Vec<(String, Word)> },
    Wait(f32),
    Set { fact: String, to: Word },
    /// What is in it, but not again until so long after it began.
    Every(f32),
    /// Works so often of a hundred times.
    Chance(f32),
}

#[derive(Clone)]
pub struct Part {
    pub kind: Kind,
    pub parts: Vec<usize>,
    pub line: usize,
    pub text: String,
}

/// One mind's whole plan; the first part is the top.
#[derive(Clone)]
pub struct Tree {
    pub name: String,
    pub parts: Vec<Part>,
}

struct Line<'a> {
    number: usize,
    far: usize,
    text: &'a str,
}

/// The trees in a text, or what is wrong with it, and in which line.
pub fn read(text: &str) -> Result<Vec<Tree>, String> {
    let mut lines: Vec<Line> = Vec::new();
    for (i, whole) in text.lines().enumerate() {
        let text = words::before_comment(whole).trim_end();
        let start = text.trim_start();
        if start.is_empty() {
            continue;
        }
        let far = text[..text.len() - start.len()].chars().map(|c| if c == '\t' { 4 } else { 1 }).sum();
        lines.push(Line { number: i + 1, far, text: start });
    }
    // from each `mind NAME` to the next
    let mut minds: Vec<(&str, &[Line])> = Vec::new();
    let mut i = 0;
    while i < lines.len() {
        let line = &lines[i];
        let name = line.text.strip_prefix("mind ").map(str::trim).filter(|name| !name.is_empty() && line.far == 0);
        let Some(name) = name else { return Err(format!("line {}: expected `mind NAME` at the left edge, found `{}`", line.number, line.text)) };
        if minds.iter().any(|mind| mind.0 == name) {
            return Err(format!("line {}: there is a mind `{name}` already", line.number));
        }
        let end = (i + 1..lines.len()).find(|&k| lines[k].far == 0).unwrap_or(lines.len());
        if end == i + 1 {
            return Err(format!("line {}: nothing is in `mind {name}`: set its lines further right", line.number));
        }
        minds.push((name, &lines[i + 1..end]));
        i = end;
    }
    minds.iter().map(|&(name, lines)| {
        let mut tree = Tree { name: name.to_string(), parts: vec![Part { kind: Kind::First, parts: Vec::new(), line: lines[0].number - 1, text: format!("mind {name}") }] };
        fill(&mut tree, 0, lines, &minds, &mut vec![name])?;
        Ok(tree)
    }).collect()
}

/// Puts lines into a part.
fn fill<'a>(tree: &mut Tree, part: usize, lines: &'a [Line<'a>], minds: &[(&'a str, &'a [Line<'a>])], inside: &mut Vec<&'a str>) -> Result<(), String> {
    let mut i = 0;
    while i < lines.len() {
        let line = &lines[i];
        if line.far != lines[0].far {
            return Err(format!("line {}: `{}` is set neither as far right as line {} nor inside anything", line.number, line.text, lines[0].number));
        }
        let end = (i + 1..lines.len()).find(|&k| lines[k].far <= line.far).unwrap_or(lines.len());
        let within = &lines[i + 1..end];
        let wrong = |what: &str| format!("line {}: {what}: `{}`", line.number, line.text);
        let (kind, body) = match line.text.strip_prefix("use ").map(str::trim) {
            Some(name) => {
                let (name, body) = *minds.iter().find(|mind| mind.0 == name).ok_or_else(|| wrong("there is no such mind"))?;
                if inside.contains(&name) {
                    return Err(wrong("a mind cannot be inside itself"));
                }
                if !within.is_empty() {
                    return Err(wrong("nothing can be inside `use`"));
                }
                inside.push(name);
                (Kind::First, body)
            }
            None => (kind(line.text).map_err(|what| wrong(&what))?, within),
        };
        let holds = matches!(kind, Kind::First | Kind::All | Kind::Every(_));
        if holds && body.is_empty() {
            return Err(wrong("nothing is inside this: set its lines further right"));
        }
        if !holds && !body.is_empty() {
            return Err(wrong("nothing can be inside this; put it and what follows it in an `all`"));
        }
        tree.parts.push(Part { kind, parts: Vec::new(), line: line.number, text: line.text.to_string() });
        let new = tree.parts.len() - 1;
        tree.parts[part].parts.push(new);
        fill(tree, new, body, minds, inside)?;
        if line.text.starts_with("use ") {
            inside.pop();
        }
        i = end;
    }
    Ok(())
}

fn kind(text: &str) -> Result<Kind, String> {
    let words = words::split(text)?;
    let seconds = |i: usize| match words.get(i).map(|word| words::value(word)) {
        Some(Value::Number(n)) if n >= 0.0 && words.len() == i + 1 => Ok(n as f32),
        _ => Err("expected one number after it".to_string()),
    };
    match words[0].as_str() {
        "first" | "all" if words.len() > 1 => Err("nothing goes after it on the line".into()),
        "first" => Ok(Kind::First),
        "all" => Ok(Kind::All),
        "wait" => Ok(Kind::Wait(seconds(1)?)),
        "every" => Ok(Kind::Every(seconds(1)?)),
        "chance" => Ok(Kind::Chance(seconds(1)?)),
        "set" if words.len() == 4 && words[2] == "=" => Ok(Kind::Set { fact: words[1].clone(), to: words::word(&words[3]) }),
        "set" => Err("expected `set FACT = VALUE`".into()),
        "if" => {
            let not = words.get(1).is_some_and(|word| word == "not");
            let rest = &words[1 + usize::from(not)..];
            let is = |sign: &str| Some(match sign {
                "==" | "=" => Is::Same,
                "!=" => Is::Not,
                "<" => Is::Less,
                ">" => Is::More,
                "<=" => Is::AtMost,
                ">=" => Is::AtLeast,
                _ => return None,
            });
            match rest {
                [fact] => Ok(Kind::If { not, fact: fact.clone(), is: Is::Yes, than: Word::Plain(Value::No) }),
                [fact, sign, than] if is(sign).is_some() => Ok(Kind::If { not, fact: fact.clone(), is: is(sign).unwrap_or(Is::Same), than: words::word(than) }),
                _ => Err("expected `if FACT`, `if not FACT` or `if FACT < VALUE` (also > <= >= == !=)".into()),
            }
        }
        "do" => {
            let name = words.get(1).filter(|name| !name.contains('=')).ok_or("expected `do ACTION name=value ...`")?;
            let with = words[2..].iter().map(|word| match word.split_once('=') {
                Some((name, value)) if !name.is_empty() && !value.is_empty() => Ok((name.to_string(), words::word(value))),
                _ => Err(format!("expected name=value, without spaces, found `{word}`")),
            }).collect::<Result<_, _>>()?;
            Ok(Kind::Do { name: name.clone(), with })
        }
        _ => Err("expected first, all, if, do, wait, set, every, chance or use".into()),
    }
}
