#!/usr/bin/env bash
curl -x http://127.0.0.1:80 http://example.com &
curl -x http://127.0.0.1:80 http://example.org &
curl -x http://127.0.0.1:80 http://example.xyz &
wait