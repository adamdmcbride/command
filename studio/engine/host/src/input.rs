use serde::de::{self, Deserialize, Deserializer, MapAccess, SeqAccess, Visitor};
use serde_json::{Map, Value};
use std::fmt;
pub struct Unique(pub Value);
impl<'de> Deserialize<'de> for Unique {
    fn deserialize<D: Deserializer<'de>>(d: D) -> Result<Self, D::Error> {
        struct V;
        impl<'de> Visitor<'de> for V {
            type Value = Unique;
            fn expecting(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
                f.write_str("unique-key JSON")
            }
            fn visit_map<A: MapAccess<'de>>(self, mut a: A) -> Result<Unique, A::Error> {
                let mut m = Map::new();
                while let Some(k) = a.next_key::<String>()? {
                    if m.contains_key(&k) {
                        return Err(de::Error::custom("duplicate receipt field"));
                    }
                    m.insert(k, a.next_value::<Unique>()?.0);
                }
                Ok(Unique(Value::Object(m)))
            }
            fn visit_seq<A: SeqAccess<'de>>(self, mut a: A) -> Result<Unique, A::Error> {
                let mut v = Vec::new();
                while let Some(x) = a.next_element::<Unique>()? {
                    v.push(x.0)
                }
                Ok(Unique(Value::Array(v)))
            }
            fn visit_unit<E>(self) -> Result<Unique, E> {
                Ok(Unique(Value::Null))
            }
            fn visit_bool<E>(self, x: bool) -> Result<Unique, E> {
                Ok(Unique(x.into()))
            }
            fn visit_i64<E>(self, x: i64) -> Result<Unique, E> {
                Ok(Unique(x.into()))
            }
            fn visit_u64<E>(self, x: u64) -> Result<Unique, E> {
                Ok(Unique(x.into()))
            }
            fn visit_f64<E>(self, x: f64) -> Result<Unique, E> {
                Ok(Unique(x.into()))
            }
            fn visit_str<E>(self, x: &str) -> Result<Unique, E> {
                Ok(Unique(x.into()))
            }
        }
        d.deserialize_any(V)
    }
}

#[test]
fn rejects_ambiguous_inputs() {
    for invalid in [
        r#"{"mac":{},"mac":{}}"#,
        r#"{"mac":{"portable":{},"port\u0061ble":{}}}"#,
        r#"{"pi":{"portable":{"path":"one","path":"two"}}}"#,
        r#"{"pi":{"portable":{"abi":"a","abi":"b"}}}"#,
        r#"{"pi":{"portable":{"sha256":"one","sha256":"two"}}}"#,
    ] {
        assert!(serde_json::from_str::<Unique>(invalid).is_err());
    }
    assert!(serde_json::from_str::<Unique>(r#"{"pi":{"portable":{"path":"ok"}}}"#).is_ok());
}
