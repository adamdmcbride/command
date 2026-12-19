use command::minds::{Minds, Senses, Value};
use command::vector::single::{v, V};

const DT: f32 = 1.0 / 60.0;
const GUARD: &str = r#"
mind guard   # the first thing that can be done is
	all
		if sees == player
		do shout what="Halt!"
		do chase to=$seen_at
	all
		if hears
		do look to=$heard_at
	use stroll

mind stroll
	all
		do walk to=(1,0,2) speed=1.5
		wait 2
		do walk to=(5,0,2) speed=1.5
"#;

fn all(_: V, _: V, _: u32, _: u32) -> bool {
    true
}
fn guard() -> (Minds, u32) {
    let mut minds = Minds::new();
    minds.read(GUARD).unwrap();
    let id = minds.add("guard", "guard", V::ZERO).unwrap();
    minds.change(id).unwrap().senses = Senses { sight: 10.0, cos: 0.5, hearing: 20.0, kinds: vec!["player".into()] };
    (minds, id)
}
fn run(minds: &mut Minds, steps: usize) {
    (0..steps).for_each(|_| minds.think(DT, &all));
}
fn doing(minds: &Minds, id: u32) -> String {
    minds.act(id).map(|act| act.name.clone()).unwrap_or_default()
}

#[test]
fn does_one_thing_after_another() {
    let (mut minds, id) = guard();
    run(&mut minds, 1);
    assert_eq!(doing(&minds, id), "walk");
    assert_eq!(minds.started(), [id]);
    assert_eq!(minds.act(id).unwrap().with[0], ("to".into(), Value::Place(v(1.0, 0.0, 2.0))));
    run(&mut minds, 50);
    assert!(minds.started().is_empty(), "it still does the same");
    minds.finish(id, true);
    run(&mut minds, 60);
    assert_eq!(doing(&minds, id), "", "it waits");
    run(&mut minds, 65);
    assert_eq!(minds.act(id).unwrap().with[0].1, Value::Place(v(5.0, 0.0, 2.0)));
    minds.finish(id, true);
    run(&mut minds, 2);
    assert_eq!(minds.act(id).unwrap().with[0].1, Value::Place(v(1.0, 0.0, 2.0)), "from the start again");
}

#[test]
fn sees_what_is_ahead_and_not_behind_or_past_a_wall() {
    let (mut minds, id) = guard();
    let player = minds.add_thing("player", v(0.0, 0.0, 5.0)); // behind: it faces -z
    run(&mut minds, 10);
    assert_eq!(doing(&minds, id), "walk");
    minds.change(player).unwrap().at = v(0.0, 0.0, -5.0);
    (0..10).for_each(|_| minds.think(DT, &|_, _, _, _| false));
    assert_eq!(doing(&minds, id), "walk");
    run(&mut minds, 10);
    assert_eq!(doing(&minds, id), "shout");
    minds.finish(id, true);
    run(&mut minds, 10);
    assert_eq!(doing(&minds, id), "chase");
    minds.change(player).unwrap().at = v(1.0, 0.0, -6.0);
    run(&mut minds, 10);
    assert_eq!(minds.act(id).unwrap().with[0].1, Value::Place(v(1.0, 0.0, -6.0)), "it follows");
    minds.change(player).unwrap().at = v(0.0, 0.0, -50.0);
    run(&mut minds, 10);
    assert_eq!(doing(&minds, id), "walk");
}

#[test]
fn equal_distances_use_id_order_and_skip_blocked_targets() {
    let (mut minds, eye) = guard();
    minds.add_thing("player", v(-1.0, 0.0, -8.0)); // Lower ID, but farther away.
    let first = minds.add_thing("player", v(1.0, 0.0, -4.0));
    let second = minds.add_thing("player", v(-1.0, 0.0, -4.0));
    run(&mut minds, 6);
    assert_eq!(minds.get(eye, "seen_id"), Value::Number(first as f64));
    (0..6).for_each(|_| minds.think(DT, &|_, to, _, _| to.x < 0.0));
    assert_eq!(minds.get(eye, "seen_id"), Value::Number(second as f64));
}

#[test]
fn hears_what_is_near() {
    let (mut minds, id) = guard();
    minds.noise(v(30.0, 0.0, 0.0), 100.0, "bang", u32::MAX); // its ears do not reach so far
    run(&mut minds, 1);
    assert_eq!(doing(&minds, id), "walk");
    minds.noise(v(15.0, 0.0, 0.0), 100.0, "bang", id); // its own
    run(&mut minds, 1);
    assert_eq!(doing(&minds, id), "walk");
    minds.noise(v(15.0, 0.0, 0.0), 100.0, "bang", u32::MAX);
    run(&mut minds, 1);
    assert_eq!(doing(&minds, id), "look");
    run(&mut minds, 70);
    assert_eq!(doing(&minds, id), "walk");
}

#[test]
fn says_why() {
    let (mut minds, id) = guard();
    run(&mut minds, 5);
    assert!(minds.why(id).contains("line 4 `if sees == player`: not so, sees is no"), "{}", minds.why(id));
    minds.add_thing("player", v(0.0, 0.0, -5.0));
    run(&mut minds, 10);
    let (why, trace) = (minds.why(id), minds.trace(id));
    assert!(why.starts_with("shout what=\"Halt!\"") && why.contains("line 4 `if sees == player`: so"), "{why}");
    assert_eq!(trace.lines().count(), 2, "{trace}");
    assert!(trace.lines().nth(1).unwrap().contains("shout") && trace.contains("because"), "{trace}");
}

#[test]
fn an_action_that_fails_tries_the_next() {
    let mut minds = Minds::new();
    minds.read("mind a\n  do one\n  all\n    do two\n    do three\n  do four").unwrap();
    let id = minds.add("a", "x", V::ZERO).unwrap();
    run(&mut minds, 1);
    for (name, worked) in [("one", false), ("two", true), ("three", false), ("four", true)] {
        assert_eq!(doing(&minds, id), name);
        minds.finish(id, worked);
        run(&mut minds, 2);
    }
    run(&mut minds, 60);
    assert_eq!(doing(&minds, id), "one", "a second later it is tried again");
}

#[test]
fn facts_numbers_and_rarely() {
    let mut minds = Minds::new();
    minds.read("mind a\n  all\n    if hp < 30\n    every 5\n      do heal\n  all\n    if not hp >= $full\n    do rest\n  do fight").unwrap();
    let id = minds.add("a", "x", V::ZERO).unwrap();
    minds.set(id, "full", Value::Number(100.0));
    minds.set(id, "hp", Value::Number(100.0));
    run(&mut minds, 1);
    assert_eq!(doing(&minds, id), "fight");
    minds.set(id, "hp", Value::Number(20.0));
    run(&mut minds, 1);
    assert_eq!(doing(&minds, id), "heal");
    minds.finish(id, true);
    run(&mut minds, 2);
    assert_eq!(doing(&minds, id), "rest");
    run(&mut minds, 310);
    assert_eq!(doing(&minds, id), "heal");
}

#[test]
fn chance_is_about_as_often_as_it_says() {
    let mut minds = Minds::new();
    minds.read("mind a\n  all\n    chance 30\n    do it\n  do other").unwrap();
    let ids: Vec<u32> = (0..1000).map(|_| minds.add("a", "x", V::ZERO).unwrap()).collect();
    run(&mut minds, 1);
    let count = ids.iter().filter(|id| doing(&minds, **id) == "it").count();
    assert!((230..370).contains(&count), "{count}");
}

#[test]
fn a_text_that_is_wrong_says_where() {
    for (text, line, what) in [
        ("guard\n  do x", 1, "mind NAME"),
        ("mind a\n  dance", 2, "expected first, all"),
        ("mind a\n  all", 2, "nothing is inside"),
        ("mind a\n  do x\n    do y", 2, "nothing can be inside"),
        ("mind a\n  do x\n\n   do y\n do z", 4, "nothing can be"),
        ("mind a\n  if hp <\n  do x", 2, "expected `if"),
        ("mind a\n  do go to", 2, "name=value"),
        ("mind a\n  use b", 2, "no such mind"),
        ("mind a\n  use a", 2, "inside itself"),
        ("mind a\n  wait long", 2, "one number"),
    ] {
        let error = Minds::new().read(text).unwrap_err();
        assert!(error.starts_with(&format!("line {line}:")) || line == 4, "{error}");
        assert!(error.contains(what), "{error}");
    }
}

#[test]
fn the_same_with_one_thread_and_eight() {
    let run = |threads: usize| {
        let (mut minds, _) = guard();
        minds.most_threads = threads;
        for i in 0..300 {
            let id = minds.add("guard", "guard", v((i % 20) as f32, 0.0, (i / 20) as f32)).unwrap();
            minds.change(id).unwrap().senses = Senses { sight: 6.0, cos: 0.2, hearing: 5.0, kinds: vec!["player".into()] };
            minds.add_thing(if i % 7 == 0 { "player" } else { "tree" }, v((i % 20) as f32 * 1.1, 0.0, (i / 20) as f32 * 0.9 - 4.0));
        }
        (0..60).map(|step| {
            minds.think(DT, &|a, b, _, _| (a.x + b.z) as i32 % 3 != 0);
            (0..600).filter(|id| (id + step) % 5 == 0).for_each(|id| minds.finish(id, true));
            (0..600).map(|id| minds.why(id)).collect::<String>()
        }).collect::<Vec<_>>()
    };
    let (one, eight) = (run(1), run(8));
    assert!(one[59].contains("chase"));
    assert!(one == eight);
}
