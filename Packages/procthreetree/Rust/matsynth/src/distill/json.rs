// SPDX-License-Identifier: MPL-2.0
//! Just enough JSON to read a manifest.
use std::collections::BTreeMap;

/// How deep lists and objects may nest. A manifest needs three levels.
const DEEPEST: usize = 64;

#[derive(Debug, Clone, PartialEq)]
pub(super) enum Json {
    Null,
    Bool(bool),
    Number(f64),
    Text(String),
    List(Vec<Json>),
    Object(BTreeMap<String, Json>),
}

pub(super) fn parse(text: &str) -> Result<Json, String> {
    // Some editors start a file with a byte order mark.
    let text = text.strip_prefix('\u{feff}').unwrap_or(text);
    let mut r = Reader { text, rest: text };
    let value = r.value(0)?;
    r.blank();
    if r.rest.is_empty() { Ok(value) } else { r.fail("expected the end") }
}

struct Reader<'a> {
    text: &'a str,
    rest: &'a str,
}

impl Reader<'_> {
    fn fail<T>(&self, what: &str) -> Result<T, String> {
        let read = &self.text[..self.text.len() - self.rest.len()];
        Err(format!("line {}: {what}", read.matches('\n').count() + 1))
    }

    fn blank(&mut self) {
        self.rest = self.rest.trim_start_matches([' ', '\t', '\n', '\r']);
    }

    /// Step over `token` if it comes next.
    fn take(&mut self, token: &str) -> bool {
        self.blank();
        let rest = self.rest.strip_prefix(token);
        self.rest = rest.unwrap_or(self.rest);
        rest.is_some()
    }

    fn value(&mut self, depth: usize) -> Result<Json, String> {
        if depth > DEEPEST {
            return self.fail("nested too deep");
        }
        if self.take("[") {
            let mut list = Vec::new();
            self.items("]", |r| {
                list.push(r.value(depth + 1)?);
                Ok(())
            })?;
            return Ok(Json::List(list));
        }
        if self.take("{") {
            let mut object = BTreeMap::new();
            self.items("}", |r| {
                if !r.take("\"") {
                    return r.fail("expected a name in quotes");
                }
                let key = r.string()?;
                if !r.take(":") {
                    return r.fail("expected ':'");
                }
                object.insert(key, r.value(depth + 1)?);
                Ok(())
            })?;
            return Ok(Json::Object(object));
        }
        if self.take("\"") {
            return self.string().map(Json::Text);
        }
        for (word, value) in
            [("true", Json::Bool(true)), ("false", Json::Bool(false)), ("null", Json::Null)]
        {
            if self.take(word) {
                return Ok(value);
            }
        }
        let numeric = |c: char| c.is_ascii_digit() || "+-.eE".contains(c);
        let end = self.rest.find(|c| !numeric(c)).unwrap_or(self.rest.len());
        let Ok(number) = self.rest[..end].parse() else { return self.fail("expected a value") };
        self.rest = &self.rest[end..];
        Ok(Json::Number(number))
    }

    /// Read items with commas between them, up to `close`.
    fn items(
        &mut self,
        close: &str,
        mut item: impl FnMut(&mut Self) -> Result<(), String>,
    ) -> Result<(), String> {
        if self.take(close) {
            return Ok(());
        }
        loop {
            item(self)?;
            if self.take(close) {
                return Ok(());
            }
            if !self.take(",") {
                return self.fail(&format!("expected ',' or '{close}'"));
            }
        }
    }

    /// The rest of a string whose opening quote has been read.
    fn string(&mut self) -> Result<String, String> {
        let mut out = String::new();
        loop {
            match self.next() {
                Some('"') => return Ok(out),
                Some('\\') => match self.next() {
                    Some(c @ ('"' | '\\' | '/')) => out.push(c),
                    Some('b') => out.push('\u{8}'),
                    Some('f') => out.push('\u{c}'),
                    Some('n') => out.push('\n'),
                    Some('r') => out.push('\r'),
                    Some('t') => out.push('\t'),
                    Some('u') => out.push(self.escaped()?),
                    _ => return self.fail("unknown escape"),
                },
                Some(c) => out.push(c),
                None => {
                    return self.fail("text without a closing quote, or with a tab or line break");
                }
            }
        }
    }

    /// The next character of a string. It stops at control characters, which JSON wants escaped.
    fn next(&mut self) -> Option<char> {
        let c = self.rest.chars().next().filter(|c| *c >= ' ')?;
        self.rest = &self.rest[c.len_utf8()..];
        Some(c)
    }

    /// The character behind `\u`, which takes a second escape if it is beyond U+FFFF.
    fn escaped(&mut self) -> Result<char, String> {
        let mut code = [self.hex(), None];
        if matches!(code[0], Some(0xD800..0xDC00)) && self.rest.starts_with("\\u") {
            self.rest = &self.rest[2..];
            code[1] = self.hex();
        }
        match char::decode_utf16(code.into_iter().flatten()).next() {
            Some(Ok(c)) => Ok(c),
            _ => self.fail("broken \\u escape"),
        }
    }

    fn hex(&mut self) -> Option<u16> {
        let digits = self.rest.get(..4).filter(|d| d.bytes().all(|b| b.is_ascii_hexdigit()))?;
        self.rest = &self.rest[4..];
        u16::from_str_radix(digits, 16).ok()
    }
}
