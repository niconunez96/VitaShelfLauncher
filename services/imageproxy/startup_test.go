package main

import "testing"

func TestListenAddress(t *testing.T) {
	tests := []struct {
		name       string
		encoreAddr string
		proxyAddr  string
		want       string
	}{
		{name: "standalone default", want: ":8090"},
		{name: "standalone override", proxyAddr: "127.0.0.1:8091", want: "127.0.0.1:8091"},
		{name: "encore assigned address", encoreAddr: "127.0.0.1:19001", want: "127.0.0.1:19001"},
		{name: "encore overrides standalone address", encoreAddr: "127.0.0.1:19001", proxyAddr: ":8090", want: "127.0.0.1:19001"},
	}
	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			t.Setenv("ENCORE_LISTEN_ADDR", tt.encoreAddr)
			t.Setenv("IMAGE_PROXY_ADDR", tt.proxyAddr)
			if got := listenAddress(); got != tt.want {
				t.Fatalf("listenAddress() = %q, want %q", got, tt.want)
			}
		})
	}
}
