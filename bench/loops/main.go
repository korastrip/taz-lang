package main

import "fmt"

func sumsq(n int64) int64 {
	var total int64
	for i := int64(1); i <= n; i++ {
		total += i * i
		if total > 1000000000000 {
			total = total % 999999999989
		}
	}
	return total
}

func collatz(start int64) int64 {
	n := start
	var steps int64
	for n != 1 {
		if n%2 == 0 {
			n = n / 2
		} else {
			n = 3*n + 1
		}
		steps++
	}
	return steps
}

func main() {
	s := sumsq(20000000)
	var best, bestn int64
	for i := int64(1); i < 300000; i++ {
		c := collatz(i)
		if c > best {
			best = c
			bestn = i
		}
	}
	fmt.Printf("%d %d %d\n", s, bestn, best)
}
