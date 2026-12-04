package main

// Fixed source-pinned commands for the finite registered-browser excursion.
// This is not a generic model setter, physical-source API or native ABI client.
import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net"
	"net/http"
	"time"
)

type nativeSourceOperation uint8

func validateNativeSourceStopFlags(names []string) error {
	if len(names) != 1 || names[0] != "native-web-stop-owned-page" {
		return errors.New("owned-page stop accepts only its single isolated flag")
	}
	return nil
}

const (
	nativeSourceYouTube nativeSourceOperation = iota + 1
	nativeSourceStopOwned
	nativeSourceFinishYouTube
)

func nativeSourcePayload(operation nativeSourceOperation, timestamp int64) ([]byte, error) {
	if timestamp < 1 {
		return nil, errors.New("invalid source command time")
	}
	var command map[string]any
	switch operation {
	case nativeSourceYouTube:
		command = map[string]any{"id": "3", "name": "youtube", "pid": "arcglass-launcher", "appType": "nativeType",
			"url": "source:youtube\r\nlaunch:menu\r\nurl:?launch=menu", "type": "menu", "reloadTV": "1", "reason": 4,
			"appLogreport": []string{}, "issuer": "", "option": map[string]any{}, "launch_source": "app#arcglass-launcher",
			"launch_module": "arcglass-launcher", "isdeeplinking": false}
	case nativeSourceStopOwned:
		command = map[string]any{"id": "arcglass-launcher", "name": "browser", "pid": "", "appType": "browserType",
			"url": "", "type": "store", "reason": 5, "stopParam": "stop"}
	case nativeSourceFinishYouTube:
		command = map[string]any{"id": "3", "name": "youtube", "appType": "nativeType", "reason": 5, "stopParam": "stop"}
	default:
		return nil, errors.New("unsupported finite source command")
	}
	raw, err := json.Marshal(command)
	if err != nil {
		return nil, err
	}
	return json.Marshal(map[string]any{"api": "setbiz", "args": map[string]any{"key": "actionSourceSwitch",
		"value": []string{fmt.Sprint(timestamp), fmt.Sprint(command["reason"]), string(raw)}}})
}

type nativeSourceClient struct{ http *http.Client }

func newNativeSourceClient() *nativeSourceClient {
	return &nativeSourceClient{http: &http.Client{Timeout: 2 * time.Second,
		Transport: &http.Transport{Proxy: nil, DisableKeepAlives: true, MaxConnsPerHost: 1,
			DialContext: (&net.Dialer{Timeout: 2 * time.Second}).DialContext},
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}}
}

func (c *nativeSourceClient) request(ctx context.Context, method, path string, body []byte) (json.RawMessage, error) {
	if err := ctx.Err(); err != nil {
		return nil, err
	}
	if (method != http.MethodPost || path != "/service/basic/tvinfo") &&
		(method != http.MethodGet || path != "/service/basic/tvinfo?api=appStack&args=%257B%257D") {
		return nil, errors.New("finite source route refused")
	}
	request, err := http.NewRequestWithContext(ctx, method, "http://127.0.0.1:9009"+path, bytes.NewReader(body))
	if err != nil {
		return nil, err
	}
	request.Header.Set("Origin", "http://127.0.0.1:8088")
	request.Header.Set("Accept", "application/json")
	request.Header.Set("Connection", "close")
	if method == http.MethodPost {
		request.Header.Set("Content-Type", "application/json")
	}
	response, err := c.http.Do(request)
	if err != nil {
		var networkError net.Error
		if errors.As(err, &networkError) && networkError.Timeout() {
			return nil, errors.New("finite source transport timed out")
		}
		return nil, errors.New("finite source transport unavailable")
	}
	defer response.Body.Close()
	if response.StatusCode != http.StatusOK {
		return nil, fmt.Errorf("finite source HTTP status %d", response.StatusCode)
	}
	raw, err := io.ReadAll(io.LimitReader(response.Body, 4097))
	if err != nil || len(raw) > 4096 {
		return nil, errors.New("finite source response bound")
	}
	var envelope struct {
		Ret  *bool           `json:"ret"`
		Code *int            `json:"code"`
		Msg  json.RawMessage `json:"msg"`
	}
	if json.Unmarshal(raw, &envelope) != nil || envelope.Ret == nil || !*envelope.Ret || envelope.Code == nil || *envelope.Code != 0 {
		return nil, errors.New("finite source command refused")
	}
	return envelope.Msg, nil
}

func (c *nativeSourceClient) command(ctx context.Context, operation nativeSourceOperation) error {
	body, err := nativeSourcePayload(operation, time.Now().UnixMilli())
	if err != nil {
		return err
	}
	_, err = c.request(ctx, http.MethodPost, "/service/basic/tvinfo", body)
	return err
}

func (c *nativeSourceClient) stack(ctx context.Context) ([]string, error) {
	msg, err := c.request(ctx, http.MethodGet, "/service/basic/tvinfo?api=appStack&args=%257B%257D", nil)
	if err != nil {
		return nil, err
	}
	var value struct {
		Stack []string `json:"appStack"`
	}
	if json.Unmarshal(msg, &value) != nil || value.Stack == nil || len(value.Stack) > 128 {
		return nil, errors.New("native app stack invalid")
	}
	return value.Stack, nil
}

func (c *nativeSourceClient) ownedCallerStack(ctx context.Context) error {
	stack, err := c.stack(ctx)
	if err != nil {
		return err
	}
	if len(stack) != 1 || stack[0] != "arcglass-launcher:browserType:main" {
		return errors.New("owned native caller is not the current app stack")
	}
	return nil
}

func (c *nativeSourceClient) controlledYouTubeStack(ctx context.Context) error {
	stack, err := c.stack(ctx)
	if err != nil {
		return err
	}
	if len(stack) != 2 || stack[0] != "arcglass-launcher:browserType:main" || stack[1] != "Youtube:nativeType:main" {
		return errors.New("controlled native excursion stack changed")
	}
	return nil
}
