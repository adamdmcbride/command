//! Words and values in the text of a mind.
use super::{tree::Word, Value};
use crate::vector::single::v;

/// A line up to `#`, where that is not in quotes.
pub fn before_comment(line: &str) -> &str {
    let mut quoted = false;
    let end = line.char_indices().find(|&(_, c)| {
        quoted ^= c == '"';
        c == '#' && !quoted
    });
    end.map_or(line, |(i, _)| &line[..i])
}

/// Splits at spaces outside quotes; the quotes stay.
pub fn split(text: &str) -> Result<Vec<String>, String> {
    let mut words = vec![String::new()];
    let mut quoted = false;
    for c in text.chars() {
        quoted ^= c == '"';
        if c.is_whitespace() && !quoted {
            words.push(String::new());
        } else if let Some(word) = words.last_mut() {
            word.push(c);
        }
    }
    words.retain(|word| !word.is_empty());
    if quoted { Err("a \" has no end".into()) } else { Ok(words) }
}

pub fn value(word: &str) -> Value {
    if let Some(text) = word.strip_prefix('"').and_then(|text| text.strip_suffix('"')) {
        return Value::Text(text.to_string());
    }
    if let Some(place) = word.strip_prefix('(').and_then(|text| text.strip_suffix(')')) {
        let parts: Vec<f32> = place.split(',').filter_map(|part| part.trim().parse().ok()).collect();
        if let [x, y, z] = parts[..] {
            return Value::Place(v(x, y, z));
        }
    }
    match (word, word.parse::<f64>()) {
        ("yes" | "true", _) => Value::Number(1.0),
        ("no" | "false", _) => Value::No,
        (_, Ok(number)) if number.is_finite() => Value::Number(number),
        _ => Value::Text(word.to_string()),
    }
}

/// `$name` is the fact by that name.
pub fn word(word: &str) -> Word {
    word.strip_prefix('$').map_or_else(|| Word::Plain(value(word)), |fact| Word::Fact(fact.to_string()))
}
