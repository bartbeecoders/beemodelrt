//! `src/lanes.rt` for plain rustc, as lists: the same to the last bit. Which of them it is so for is kept as all bits or
//! none, and what is picked is picked with those bits and not by asking: so the compiler works a whole list out at once.
#[inline(always)] fn bits(so: bool) -> u32 { if so { !0 } else { 0 } }
#[derive(Clone, Copy, Debug)]
pub(crate) struct Four([f32; 4]);
#[derive(Clone, Copy, Debug)]
pub(crate) struct Fours([u32; 4]);
impl Four {
    #[inline(always)] pub fn all(v: f32) -> Four { Four([v; 4]) }
    #[inline(always)] pub fn of(v: [f32; 4]) -> Four { Four(v) }
    #[inline(always)] pub fn list(self) -> [f32; 4] { self.0 }
    #[inline(always)] pub fn above(self, o: Four) -> Fours { Fours(std::array::from_fn(|i| bits(self.0[i] > o.0[i]))) }
    #[inline(always)] pub fn below(self, o: Four) -> Fours { Fours(std::array::from_fn(|i| bits(self.0[i] < o.0[i]))) }
    #[inline(always)] pub fn is(self, o: Four) -> Fours { Fours(std::array::from_fn(|i| bits(self.0[i] == o.0[i]))) }
    #[inline(always)] pub fn root(self) -> Four { Four(std::array::from_fn(|i| self.0[i].sqrt())) }
    #[inline(always)] pub fn size(self) -> Four { Four(std::array::from_fn(|i| self.0[i].abs())) }
}
impl Fours {
    #[inline(always)] pub fn of(v: [bool; 4]) -> Fours { Fours(std::array::from_fn(|i| bits(v[i]))) }
    #[inline(always)] pub fn and(self, o: Fours) -> Fours { Fours(std::array::from_fn(|i| self.0[i] & o.0[i])) }
    #[inline(always)] pub fn not(self) -> Fours { Fours(std::array::from_fn(|i| !self.0[i])) }
    #[inline(always)] pub fn any(self) -> bool { self.0[0] | self.0[1] | self.0[2] | self.0[3] != 0 }
    #[inline(always)] pub fn pick(self, yes: Four, no: Four) -> Four { Four(std::array::from_fn(|i| f32::from_bits(yes.0[i].to_bits() & self.0[i] | no.0[i].to_bits() & !self.0[i]))) }
}
impl std::ops::Add for Four { type Output = Four; #[inline(always)] fn add(self, o: Four) -> Four { Four(std::array::from_fn(|i| self.0[i] + o.0[i])) } }
impl std::ops::Sub for Four { type Output = Four; #[inline(always)] fn sub(self, o: Four) -> Four { Four(std::array::from_fn(|i| self.0[i] - o.0[i])) } }
impl std::ops::Mul for Four { type Output = Four; #[inline(always)] fn mul(self, o: Four) -> Four { Four(std::array::from_fn(|i| self.0[i] * o.0[i])) } }
impl std::ops::Neg for Four { type Output = Four; #[inline(always)] fn neg(self) -> Four { Four(std::array::from_fn(|i| -self.0[i])) } }
impl std::ops::Div for Four { type Output = Four; #[inline(always)] fn div(self, o: Four) -> Four { Four(std::array::from_fn(|i| self.0[i] / o.0[i])) } }
#[inline(always)]
pub(crate) fn across(a: Four, b: Four, c: Four, d: Four) -> [Four; 4] { std::array::from_fn(|i| Four([a.0[i], b.0[i], c.0[i], d.0[i]])) }

#[derive(Clone, Copy, Debug)]
pub(crate) struct Eight([f32; 8]);
#[derive(Clone, Copy, Debug)]
pub(crate) struct Eights([u32; 8]);
impl Eight {
    #[inline(always)] pub fn all(v: f32) -> Eight { Eight([v; 8]) }
    #[inline(always)] pub fn of(v: [f32; 8]) -> Eight { Eight(v) }
    #[inline(always)] pub fn list(self) -> [f32; 8] { self.0 }
    #[inline(always)] pub fn above(self, o: Eight) -> Eights { Eights(std::array::from_fn(|i| bits(self.0[i] > o.0[i]))) }
    #[inline(always)] pub fn below(self, o: Eight) -> Eights { Eights(std::array::from_fn(|i| bits(self.0[i] < o.0[i]))) }
    #[inline(always)] pub fn is(self, o: Eight) -> Eights { Eights(std::array::from_fn(|i| bits(self.0[i] == o.0[i]))) }
    #[inline(always)] pub fn root(self) -> Eight { Eight(std::array::from_fn(|i| self.0[i].sqrt())) }
    #[inline(always)] pub fn size(self) -> Eight { Eight(std::array::from_fn(|i| self.0[i].abs())) }
    #[inline(always)] pub fn join(a: Four, b: Four) -> Eight { Eight(std::array::from_fn(|i| if i < 4 { a.0[i] } else { b.0[i - 4] })) }
    #[inline(always)] pub fn halves(self) -> (Four, Four) { (Four(std::array::from_fn(|i| self.0[i])), Four(std::array::from_fn(|i| self.0[i + 4]))) }
}
impl Eights {
    #[inline(always)] pub fn of(v: [bool; 8]) -> Eights { Eights(std::array::from_fn(|i| bits(v[i]))) }
    #[inline(always)] pub fn and(self, o: Eights) -> Eights { Eights(std::array::from_fn(|i| self.0[i] & o.0[i])) }
    #[inline(always)] pub fn not(self) -> Eights { Eights(std::array::from_fn(|i| !self.0[i])) }
    #[inline(always)] pub fn any(self) -> bool { self.0.iter().fold(0, |all, b| all | *b) != 0 }
    #[inline(always)] pub fn pick(self, yes: Eight, no: Eight) -> Eight { Eight(std::array::from_fn(|i| f32::from_bits(yes.0[i].to_bits() & self.0[i] | no.0[i].to_bits() & !self.0[i]))) }
}
impl std::ops::Add for Eight { type Output = Eight; #[inline(always)] fn add(self, o: Eight) -> Eight { Eight(std::array::from_fn(|i| self.0[i] + o.0[i])) } }
impl std::ops::Sub for Eight { type Output = Eight; #[inline(always)] fn sub(self, o: Eight) -> Eight { Eight(std::array::from_fn(|i| self.0[i] - o.0[i])) } }
impl std::ops::Mul for Eight { type Output = Eight; #[inline(always)] fn mul(self, o: Eight) -> Eight { Eight(std::array::from_fn(|i| self.0[i] * o.0[i])) } }
impl std::ops::Neg for Eight { type Output = Eight; #[inline(always)] fn neg(self) -> Eight { Eight(std::array::from_fn(|i| -self.0[i])) } }
impl std::ops::Div for Eight { type Output = Eight; #[inline(always)] fn div(self, o: Eight) -> Eight { Eight(std::array::from_fn(|i| self.0[i] / o.0[i])) } }
