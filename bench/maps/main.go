package main

import (
	"fmt"
	"strconv"
)

// Same operations as main.tz: has(), then get, then set (three lookups).
func main() {
	counts := map[string]int64{}
	var distinct int64
	x := int64(7)
	for i := 0; i < 1000000; i++ {
		x = (x*1103515245 + 12345) % 2147483648
		w := "w" + strconv.FormatInt(x%20000, 10)
		if _, ok := counts[w]; ok {
			counts[w] = counts[w] + 1
		} else {
			counts[w] = 1
			distinct++
		}
	}
	var check int64
	for k := int64(0); k < 20000; k++ {
		w := "w" + strconv.FormatInt(k, 10)
		if _, ok := counts[w]; ok {
			check = (check*31 + counts[w]) % 1000000007
		}
	}
	squares := map[int64]int64{}
	for i := int64(0); i < 500000; i++ {
		squares[i*7919%1000003] = i
	}
	var hits, sum int64
	for i := int64(0); i < 1000000; i++ {
		if _, ok := squares[i]; ok {
			hits++
			sum += squares[i]
		}
	}
	fmt.Println(distinct, check, hits, sum)
}
