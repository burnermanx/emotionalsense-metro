FROM golang:1.27.5-bookworm@sha256:d545147393d9f53226bb60624f0f53a6173493c9d3eb456ec800e15b9152036e AS build
# empty without BuildKit: Go then builds for this machine
ARG TARGETOS
ARG TARGETARCH
ARG VERSION=dev
WORKDIR /src
COPY . .
RUN CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH GOPROXY=off GOTOOLCHAIN=local \
    go build -buildvcs=false -trimpath -ldflags "-s -w -X main.version=$VERSION" -o /out/metro-server . \
 && mkdir -m 1777 /out/tmp && mkdir -p /out/etc/ssl/certs /out/licenses \
 && cp /etc/ssl/certs/ca-certificates.crt /out/etc/ssl/certs/ && cp /usr/local/go/LICENSE /out/licenses/go
FROM scratch
COPY --from=build /out/ /
USER 65532:65532
ENV METRO_LISTEN=:47310
EXPOSE 47310/udp
HEALTHCHECK --interval=30s --timeout=3s --start-period=5s CMD ["/metro-server", "status"]
ENTRYPOINT ["/metro-server"]
