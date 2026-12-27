//! `src/lanes.rt` for plain rustc, as lists: the same but for rounding.
macro_rules! lanes { ($Of:ident $Yes:ident $n:literal) => {
    #[derive(Clone, Copy)]
    pub struct $Of([f32; $n]);
    #[derive(Clone, Copy)]
    pub struct $Yes([bool; $n]);
    impl $Of {
        pub fn all(v: f32) -> $Of { $Of([v; $n]) }
        pub fn of(v: [f32; $n]) -> $Of { $Of(v) }
        pub fn first(v: &[f32]) -> $Of { $Of(std::array::from_fn(|i| v[i])) }
        pub fn list(self) -> [f32; $n] { self.0 }
        fn two<F: Fn(f32, f32) -> f32>(self, o: $Of, f: F) -> $Of { $Of(std::array::from_fn(|i| f(self.0[i], o.0[i]))) }
        pub fn low(self, o: $Of) -> $Of { self.two(o, |a, b| if a < b { a } else { b }) }
        pub fn high(self, o: $Of) -> $Of { self.two(o, |a, b| if a > b { a } else { b }) }
        pub fn below(self, o: $Of) -> $Yes { $Yes(std::array::from_fn(|i| self.0[i] < o.0[i])) }
        pub fn upto(self, o: $Of) -> $Yes { $Yes(std::array::from_fn(|i| self.0[i] <= o.0[i])) }
        pub fn with(self, a: $Of, b: $Of) -> $Of { self + a * b }
    }
    impl $Yes {
        pub fn and(self, o: $Yes) -> $Yes { $Yes(std::array::from_fn(|i| self.0[i] && o.0[i])) }
        pub fn bits(self) -> u32 { let mut b = 0; for i in 0..$n { if self.0[i] { b |= 1 << i; } } b }
    }
    impl std::ops::Add for $Of { type Output = $Of; fn add(self, o: $Of) -> $Of { self.two(o, |a, b| a + b) } }
    impl std::ops::Sub for $Of { type Output = $Of; fn sub(self, o: $Of) -> $Of { self.two(o, |a, b| a - b) } }
    impl std::ops::Mul for $Of { type Output = $Of; fn mul(self, o: $Of) -> $Of { self.two(o, |a, b| a * b) } }
    impl std::ops::Div for $Of { type Output = $Of; fn div(self, o: $Of) -> $Of { self.two(o, |a, b| a / b) } }
} }
lanes!(Eight Eights 8);
lanes!(Four Fours 4);
