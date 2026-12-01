package main

import "fmt"

// float64(...) around each product forbids Go from fusing it into an FMA.
func main() {
	const w, h, maxit = 1000, 1000, 50
	var total int64
	for py := 0; py < h; py++ {
		ci := float64(py)*2.0/float64(h) - 1.0
		for px := 0; px < w; px++ {
			cr := float64(px)*3.0/float64(w) - 2.0
			zr, zi, zr2, zi2 := 0.0, 0.0, 0.0, 0.0
			i := int64(0)
			for i < maxit && zr2+zi2 <= 4.0 {
				zri := float64(zr * zi)
				zi = zri + zri + ci
				zr = zr2 - zi2 + cr
				zr2 = float64(zr * zr)
				zi2 = float64(zi * zi)
				i++
			}
			total += i
		}
	}
	fmt.Println(total)
}
