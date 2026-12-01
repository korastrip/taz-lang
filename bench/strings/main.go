package main

import (
	"fmt"
	"strconv"
	"strings"
)

func main() {
	parts := []string{}
	var total int64
	for i := int64(0); i < 1000000; i++ {
		s := "item-" + strconv.FormatInt(i, 10) + "-" + strconv.FormatInt(i%97, 10)
		total += int64(len(s))
		parts = append(parts, s)
	}
	joined := strings.Join(parts, ",")
	var h int64
	n := int64(len(joined))
	for k := int64(0); k < n; k++ {
		h = (h*31 + int64(joined[k])) % 1000000007
	}
	acc := ""
	for i := 0; i < 20000; i++ {
		acc = acc + "ab"
	}
	fmt.Println(total, n, h, len(acc))
}
