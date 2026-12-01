package main

import "fmt"

type Vec2 struct {
	x, y int64
}

type Particle struct {
	pos, vel Vec2
}

func (v Vec2) add(o Vec2) Vec2 {
	return Vec2{x: v.x + o.x, y: v.y + o.y}
}

func (v Vec2) dot(o Vec2) int64 {
	return v.x*o.x + v.y*o.y
}

func (pt Particle) step(w, h int64) Particle {
	p := pt.pos.add(pt.vel)
	v := pt.vel
	if p.x < 0 {
		p.x = -p.x
		v.x = -v.x
	}
	if p.x >= w {
		p.x = 2*(w-1) - p.x
		v.x = -v.x
	}
	if p.y < 0 {
		p.y = -p.y
		v.y = -v.y
	}
	if p.y >= h {
		p.y = 2*(h-1) - p.y
		v.y = -v.y
	}
	return Particle{pos: p, vel: v}
}

func (pt Particle) energy() int64 {
	return pt.vel.dot(pt.vel)
}

func next(x int64) int64 {
	return (x*1103515245 + 12345) % 2147483648
}

func main() {
	ps := []Particle{}
	x := int64(1)
	for i := 0; i < 1000; i++ {
		x = next(x)
		px := x % 1000
		x = next(x)
		py := x % 1000
		x = next(x)
		vx := x%11 - 5
		x = next(x)
		vy := x%11 - 5
		ps = append(ps, Particle{pos: Vec2{px, py}, vel: Vec2{vx, vy}})
	}
	n := len(ps)
	var check int64
	for step := 0; step < 10000; step++ {
		for i := 0; i < n; i++ {
			ps[i] = ps[i].step(1000, 1000)
		}
		if step%1000 == 0 {
			for _, p := range ps {
				check = (check*31 + p.pos.x*1000 + p.pos.y + p.energy()) % 1000000007
			}
		}
	}
	fmt.Println(check)
}
