#!/bin/sh
# Verify the IPFW syntax used when Restrict to Alias is selected.
set -e
ipfw -n add 12999 divert 990 tcp from any to 'table(1)' 443 out via igc3 not diverted not sockarg
ipfw -n add 12999 divert 990 tcp from 'table(1)' 443 to any in recv igc3 not diverted not sockarg
ipfw -n add 12999 divert 990 udp from any to 'table(1)' 443 out via igc3 not diverted not sockarg
