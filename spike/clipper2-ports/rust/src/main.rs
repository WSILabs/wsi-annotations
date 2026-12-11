//! Rust side of the spike: runs out/cases.txt with one of the Rust options, printing
//! results in the same format as cpp/harness.cpp (see there).
//!
//!     harness_rust <port> <cases.txt> <results.txt>
//!
//! Ports:
//!   clipper2-rust   pure-Rust port (larsbrubaker)
//!   clipper2-rs     pure-Rust port (serdarvaran)
//!   clipper2        safe API over the C++ library through clipper2c-sys (tirithen)
//!   i_overlay       a different engine (the one behind the geo crate): booleans only
//!
//! A panic is caught per case and reported as "ERR panic: ...". What a port doesn't offer
//! is reported as "ERR unsupported: ...", so it isn't counted as a wrong answer.

use std::fs::File;
use std::io::{BufRead, BufReader, BufWriter, Write};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::time::Instant;

type Pt = (i64, i64);
type Path = Vec<Pt>;

struct Case {
    name: String,
    reps: usize,
    op: Vec<String>,
    subjects: Vec<Path>,
    opens: Vec<Path>,
    clips: Vec<Path>,
}

#[derive(Default)]
struct Out {
    closed: Vec<Path>,
    open: Vec<Path>,
    tree: Vec<(usize, Path)>, // pre-order, depth 1 = outer
    err: Option<String>,
}

fn unsupported(what: &str) -> Out {
    Out { err: Some(format!("unsupported: {what}")), ..Default::default() }
}

fn f(s: &str) -> f64 {
    s.parse().unwrap_or(0.0)
}

// ---- clipper2-rust (larsbrubaker) -------------------------------------------------

mod lars {
    use super::*;
    use port_lars as c;

    fn paths(p: &[Path]) -> c::Paths64 {
        p.iter().map(|r| r.iter().map(|&(x, y)| c::Point64::new(x, y)).collect()).collect()
    }
    fn back(p: &c::Paths64) -> Vec<Path> {
        p.iter().map(|r| r.iter().map(|q| (q.x, q.y)).collect()).collect()
    }
    fn ct(s: &str) -> c::ClipType {
        match s {
            "intersection" => c::ClipType::Intersection,
            "union" => c::ClipType::Union,
            "difference" => c::ClipType::Difference,
            "xor" => c::ClipType::Xor,
            _ => c::ClipType::NoClip,
        }
    }
    fn fr(s: &str) -> c::FillRule {
        match s {
            "nonzero" => c::FillRule::NonZero,
            "positive" => c::FillRule::Positive,
            "negative" => c::FillRule::Negative,
            _ => c::FillRule::EvenOdd,
        }
    }
    fn jt(s: &str) -> c::JoinType {
        match s {
            "square" => c::JoinType::Square,
            "bevel" => c::JoinType::Bevel,
            "round" => c::JoinType::Round,
            _ => c::JoinType::Miter,
        }
    }
    fn et(s: &str) -> c::EndType {
        match s {
            "joined" => c::EndType::Joined,
            "butt" => c::EndType::Butt,
            "square" => c::EndType::Square,
            "round" => c::EndType::Round,
            _ => c::EndType::Polygon,
        }
    }
    fn walk(tree: &c::PolyTree64, idx: usize, depth: usize, out: &mut Vec<(usize, Path)>) {
        for &ch in tree.nodes[idx].children() {
            let poly = tree.nodes[ch].polygon();
            out.push((depth, poly.iter().map(|q| (q.x, q.y)).collect()));
            walk(tree, ch, depth + 1, out);
        }
    }

    pub fn run(k: &Case) -> Out {
        let mut o = Out::default();
        match k.op[0].as_str() {
            "bool" => {
                let mut cl = c::Clipper64::new();
                if !k.subjects.is_empty() { cl.add_subject(&paths(&k.subjects)); }
                if !k.opens.is_empty() { cl.add_open_subject(&paths(&k.opens)); }
                if !k.clips.is_empty() { cl.add_clip(&paths(&k.clips)); }
                let mut open = c::Paths64::new();
                let ok = if k.op[3] == "tree" {
                    let mut tree = c::PolyTree64::new();
                    let ok = cl.execute_tree(ct(&k.op[1]), fr(&k.op[2]), &mut tree, &mut open);
                    walk(&tree, 0, 1, &mut o.tree);
                    ok
                } else {
                    let mut closed = c::Paths64::new();
                    let ok = cl.execute(ct(&k.op[1]), fr(&k.op[2]), &mut closed, Some(&mut open));
                    o.closed = back(&closed);
                    ok
                };
                o.open = back(&open);
                if !ok { o.err = Some("Execute returned false".into()); }
            }
            "offset" => {
                let mut co = c::ClipperOffset::new(f(&k.op[4]), f(&k.op[5]), false, false);
                // Closed paths are united first, as wsi-annotations and openscope-qt do.
                let mut subjects = paths(&k.subjects);
                if k.op[3] == "polygon" && !subjects.is_empty() {
                    let mut cl = c::Clipper64::new();
                    cl.add_subject(&subjects);
                    let mut united = c::Paths64::new();
                    cl.execute(c::ClipType::Union, c::FillRule::NonZero, &mut united, None);
                    subjects = united;
                }
                if !subjects.is_empty() { co.add_paths(&subjects, jt(&k.op[2]), et(&k.op[3])); }
                if !k.opens.is_empty() { co.add_paths(&paths(&k.opens), jt(&k.op[2]), et(&k.op[3])); }
                let mut sol = c::Paths64::new();
                co.execute(f(&k.op[1]), &mut sol);
                if co.error_code() != 0 { o.err = Some(format!("offset error {}", co.error_code())); }
                o.closed = back(&sol);
            }
            "simplify" => {
                let closed = k.op[2] == "closed";
                let r = back(&c::simplify_paths(&paths(if closed { &k.subjects } else { &k.opens }), f(&k.op[1]), closed));
                if closed { o.closed = r } else { o.open = r }
            }
            other => o.err = Some(format!("unknown op {other}")),
        }
        o
    }
}

// ---- clipper2-rs (serdarvaran) -------------------------------------------------------

mod serdar {
    use super::*;
    use port_serdar as c;

    fn paths(p: &[Path]) -> c::Paths64 {
        p.iter().map(|r| r.iter().map(|&(x, y)| c::Point64::new(x, y)).collect()).collect()
    }
    fn back(p: &c::Paths64) -> Vec<Path> {
        p.iter().map(|r| r.iter().map(|q| (q.x, q.y)).collect()).collect()
    }
    fn ct(s: &str) -> c::ClipType {
        match s {
            "intersection" => c::ClipType::Intersection,
            "union" => c::ClipType::Union,
            "difference" => c::ClipType::Difference,
            "xor" => c::ClipType::Xor,
            _ => c::ClipType::NoClip,
        }
    }
    fn fr(s: &str) -> c::FillRule {
        match s {
            "nonzero" => c::FillRule::NonZero,
            "positive" => c::FillRule::Positive,
            "negative" => c::FillRule::Negative,
            _ => c::FillRule::EvenOdd,
        }
    }
    fn jt(s: &str) -> c::JoinType {
        match s {
            "square" => c::JoinType::Square,
            "bevel" => c::JoinType::Bevel,
            "round" => c::JoinType::Round,
            _ => c::JoinType::Miter,
        }
    }
    fn et(s: &str) -> c::EndType {
        match s {
            "joined" => c::EndType::Joined,
            "butt" => c::EndType::Butt,
            "square" => c::EndType::Square,
            "round" => c::EndType::Round,
            _ => c::EndType::Polygon,
        }
    }
    fn walk(tree: &c::PolyTree64, ids: &[usize], depth: usize, out: &mut Vec<(usize, Path)>) {
        for &id in ids {
            let n = tree.node(id);
            out.push((depth, n.polygon.iter().map(|q| (q.x, q.y)).collect()));
            walk(tree, &n.children, depth + 1, out);
        }
    }

    pub fn run(k: &Case) -> Out {
        let mut o = Out::default();
        match k.op[0].as_str() {
            "bool" => {
                let mut cl = c::Clipper64::new();
                if !k.subjects.is_empty() { cl.add_subject(&paths(&k.subjects)); }
                if !k.opens.is_empty() { cl.add_open_subject(&paths(&k.opens)); }
                if !k.clips.is_empty() { cl.add_clip(&paths(&k.clips)); }
                if k.op[3] == "tree" {
                    match cl.execute_tree(ct(&k.op[1]), fr(&k.op[2])) {
                        Ok((tree, open)) => {
                            walk(&tree, tree.roots(), 1, &mut o.tree);
                            o.open = back(&open);
                        }
                        Err(e) => o.err = Some(format!("{e:?}")),
                    }
                } else {
                    match cl.execute(ct(&k.op[1]), fr(&k.op[2])) {
                        Ok(s) => {
                            o.closed = back(&s.closed);
                            o.open = back(&s.open);
                        }
                        Err(e) => o.err = Some(format!("{e:?}")),
                    }
                }
            }
            "offset" => {
                let mut co = c::ClipperOffset::new(f(&k.op[4]), f(&k.op[5]), false, false);
                // Closed paths are united first, as wsi-annotations and openscope-qt do.
                let mut subjects = paths(&k.subjects);
                if k.op[3] == "polygon" && !subjects.is_empty() {
                    let mut cl = c::Clipper64::new();
                    cl.add_subject(&subjects);
                    match cl.execute(c::ClipType::Union, c::FillRule::NonZero) {
                        Ok(s) => subjects = s.closed,
                        Err(e) => return Out { err: Some(format!("{e:?}")), ..Default::default() },
                    }
                }
                if !subjects.is_empty() { co.add_paths(&subjects, jt(&k.op[2]), et(&k.op[3])); }
                if !k.opens.is_empty() { co.add_paths(&paths(&k.opens), jt(&k.op[2]), et(&k.op[3])); }
                match co.execute(f(&k.op[1])) {
                    Ok(sol) => o.closed = back(&sol),
                    Err(e) => o.err = Some(format!("{e:?}")),
                }
            }
            "simplify" => {
                let closed = k.op[2] == "closed";
                let r = back(&c::simplify_paths(&paths(if closed { &k.subjects } else { &k.opens }), f(&k.op[1]), closed));
                if closed { o.closed = r } else { o.open = r }
            }
            other => o.err = Some(format!("unknown op {other}")),
        }
        o
    }
}

// ---- clipper2 (tirithen): the C++ library through clipper2c-sys -------------------------

mod wrap {
    use super::*;
    use wrap_cpp as c;
    type P = c::One; // no scaling: integer coordinates pass through f64 unchanged up to 2^53

    fn paths(p: &[Path]) -> c::Paths<P> {
        let v: Vec<Vec<(f64, f64)>> = p.iter().map(|r| r.iter().map(|&(x, y)| (x as f64, y as f64)).collect()).collect();
        v.into()
    }
    fn back(p: &c::Paths<P>) -> Vec<Path> {
        p.iter().map(|r| r.iter().map(|q| (q.x().round() as i64, q.y().round() as i64)).collect()).collect()
    }
    fn fr(s: &str) -> c::FillRule {
        match s {
            "nonzero" => c::FillRule::NonZero,
            "positive" => c::FillRule::Positive,
            "negative" => c::FillRule::Negative,
            _ => c::FillRule::EvenOdd,
        }
    }
    fn jt(s: &str) -> c::JoinType {
        match s {
            "square" => c::JoinType::Square,
            "bevel" => c::JoinType::Bevel,
            "round" => c::JoinType::Round,
            _ => c::JoinType::Miter,
        }
    }
    fn et(s: &str) -> c::EndType {
        match s {
            "joined" => c::EndType::Joined,
            "butt" => c::EndType::Butt,
            "square" => c::EndType::Square,
            "round" => c::EndType::Round,
            _ => c::EndType::Polygon,
        }
    }

    pub fn run(k: &Case) -> Out {
        let mut o = Out::default();
        match k.op[0].as_str() {
            "bool" => {
                if k.op[3] == "tree" { return unsupported("no PolyTree in the safe API"); }
                if !k.opens.is_empty() { return unsupported("open-path results aren't returned"); }
                let (s, cl, rule) = (paths(&k.subjects), paths(&k.clips), fr(&k.op[2]));
                let r = match k.op[1].as_str() {
                    "intersection" => c::intersect(s, cl, rule),
                    "union" => c::union(s, cl, rule),
                    "difference" => c::difference(s, cl, rule),
                    "xor" => c::xor(s, cl, rule),
                    other => return Out { err: Some(format!("unknown clip type {other}")), ..Default::default() },
                };
                match r {
                    Ok(p) => o.closed = back(&p),
                    Err(e) => o.err = Some(format!("{e:?}")),
                }
            }
            "offset" => {
                if f(&k.op[5]) != 0.0 { return unsupported("arc tolerance"); }
                // Closed paths are united first, as wsi-annotations and openscope-qt do.
                let mut all = if k.op[3] == "polygon" && !k.subjects.is_empty() {
                    match c::union(paths(&k.subjects), paths(&[]), c::FillRule::NonZero) {
                        Ok(p) => back(&p),
                        Err(e) => return Out { err: Some(format!("{e:?}")), ..Default::default() },
                    }
                } else {
                    k.subjects.clone()
                };
                all.extend(k.opens.iter().cloned());
                let r = c::inflate(paths(&all), f(&k.op[1]), jt(&k.op[2]), et(&k.op[3]), f(&k.op[4]));
                o.closed = back(&r);
            }
            "simplify" => {
                let closed = k.op[2] == "closed";
                let r = back(&c::simplify(paths(if closed { &k.subjects } else { &k.opens }), f(&k.op[1]), !closed));
                if closed { o.closed = r } else { o.open = r }
            }
            other => o.err = Some(format!("unknown op {other}")),
        }
        o
    }
}

// ---- i_overlay: a different engine, booleans only ----------------------------------------

mod iov {
    use super::*;
    use i_overlay::core::fill_rule::FillRule;
    use i_overlay::core::overlay::Overlay;
    use i_overlay::core::overlay_rule::OverlayRule;
    use i_overlay::i_float::int::point::IntPoint;

    fn contours(p: &[Path]) -> Vec<Vec<IntPoint<i64>>> {
        p.iter().map(|r| r.iter().map(|&(x, y)| IntPoint::new(x, y)).collect()).collect()
    }

    pub fn run(k: &Case) -> Out {
        let mut o = Out::default();
        if k.op[0] != "bool" { return unsupported("only booleans are compared (its offset needs valid input)"); }
        if !k.opens.is_empty() { return unsupported("open paths go through a separate polyline API"); }
        let rule = match k.op[1].as_str() {
            "intersection" => OverlayRule::Intersect,
            "union" => OverlayRule::Union,
            "difference" => OverlayRule::Difference,
            _ => OverlayRule::Xor,
        };
        let fill = match k.op[2].as_str() {
            "nonzero" => FillRule::NonZero,
            "positive" => FillRule::Positive,
            "negative" => FillRule::Negative,
            _ => FillRule::EvenOdd,
        };
        let shapes = Overlay::from_subj_and_clip(&contours(&k.subjects), &contours(&k.clips)).overlay(rule, fill);
        for shape in &shapes {
            for (i, contour) in shape.iter().enumerate() {
                let p: Path = contour.iter().map(|q| (q.x, q.y)).collect();
                if k.op[3] == "tree" {
                    o.tree.push((if i == 0 { 1 } else { 2 }, p));
                } else {
                    o.closed.push(p);
                }
            }
        }
        o
    }
}

// ---- driver ---------------------------------------------------------------------------------

fn run_case(port: &str, k: &Case) -> Out {
    let r = catch_unwind(AssertUnwindSafe(|| match port {
        "clipper2-rust" => lars::run(k),
        "clipper2-rs" => serdar::run(k),
        "clipper2" => wrap::run(k),
        "i_overlay" => iov::run(k),
        _ => unreachable!(),
    }));
    r.unwrap_or_else(|e| {
        let msg = e.downcast_ref::<String>().cloned()
            .or_else(|| e.downcast_ref::<&str>().map(|s| s.to_string()))
            .unwrap_or_else(|| "?".into());
        Out { err: Some(format!("panic: {}", msg.replace('\n', " "))), ..Default::default() }
    })
}

fn write_path(w: &mut impl Write, tag: &str, depth: Option<usize>, p: &Path) {
    let mut s = String::with_capacity(p.len() * 16 + 8);
    s.push_str(tag);
    if let Some(d) = depth {
        s.push(' ');
        s.push_str(&d.to_string());
    }
    for &(x, y) in p {
        s.push(' ');
        s.push_str(&x.to_string());
        s.push(' ');
        s.push_str(&y.to_string());
    }
    s.push('\n');
    w.write_all(s.as_bytes()).unwrap();
}

fn parse_path(fields: &[&str]) -> Path {
    fields.chunks_exact(2).map(|c| (c[0].parse().unwrap(), c[1].parse().unwrap())).collect()
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let ports = ["clipper2-rust", "clipper2-rs", "clipper2", "i_overlay"];
    if args.len() != 4 || !ports.contains(&args[1].as_str()) {
        eprintln!("usage: harness_rust <{}> <cases.txt> <results.txt>", ports.join("|"));
        std::process::exit(2);
    }
    std::panic::set_hook(Box::new(|_| {})); // panics are reported per case instead
    let port = args[1].as_str();
    let input = BufReader::new(File::open(&args[2]).expect("open cases"));
    let mut w = BufWriter::with_capacity(1 << 20, File::create(&args[3]).expect("create results"));
    let mut k: Option<Case> = None;
    let mut n = 0;
    for line in input.lines() {
        let line = line.unwrap();
        let fields: Vec<&str> = line.split_whitespace().collect();
        if fields.is_empty() { continue; }
        match fields[0] {
            "CASE" => {
                let reps = fields.get(2).and_then(|s| s.parse().ok()).filter(|&r: &usize| r >= 1 && fields.len() == 3);
                let Some(reps) = reps else {
                    eprintln!("bad CASE line: {line}");
                    std::process::exit(2);
                };
                k = Some(Case { name: fields[1].into(), reps, op: vec![], subjects: vec![], opens: vec![], clips: vec![] });
            }
            "OP" => k.as_mut().unwrap().op = fields[1..].iter().map(|s| s.to_string()).collect(),
            "S" => k.as_mut().unwrap().subjects.push(parse_path(&fields[1..])),
            "O" => k.as_mut().unwrap().opens.push(parse_path(&fields[1..])),
            "C" => k.as_mut().unwrap().clips.push(parse_path(&fields[1..])),
            "END" => {
                let c = k.take().unwrap();
                writeln!(w, "CASE {}", c.name).unwrap();
                let mut times = Vec::with_capacity(c.reps);
                let mut first = None;
                for i in 0..c.reps {
                    let t0 = Instant::now();
                    let r = run_case(port, &c);
                    times.push(t0.elapsed().as_nanos());
                    if i == 0 { first = Some(r); }
                }
                let r = first.unwrap();
                if let Some(e) = &r.err {
                    writeln!(w, "ERR {e}").unwrap();
                } else {
                    for p in &r.closed { write_path(&mut w, "P", None, p); }
                    for p in &r.open { write_path(&mut w, "L", None, p); }
                    for (d, p) in &r.tree { write_path(&mut w, "N", Some(*d), p); }
                }
                times.sort();
                writeln!(w, "TIME {}\nEND", times[times.len() / 2]).unwrap();
                n += 1;
            }
            _ => {}
        }
    }
    w.flush().unwrap();
    eprintln!("{port}: {n} cases");
}
