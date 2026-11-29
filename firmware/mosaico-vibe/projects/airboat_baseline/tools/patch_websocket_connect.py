"""Generate the pinned WebSocket coexistence patch without editing managed files."""
import argparse
import hashlib
from pathlib import Path

BASE_SHA256 = '30d7d7d2eb02782557a79909df9647a4b8aef09d504735758c31110479acb51c'
BEFORE = '''            int result = esp_transport_connect(client->transport,
                                               client->config->host,
                                               client->config->port,
                                               client->config->network_timeout_ms);
'''
AFTER = '''            /* AirBoat: TLS may briefly inherit tcpip priority through a
             * shared mutex. Holding client->lock across the whole handshake
             * keeps that inherited priority until connect returns. The worker
             * owns INIT and transport lifetime; stop waits for STOPPED_BIT.
             * Drop only the client mutex during blocking connect, then honor a
             * concurrent stop before publishing CONNECTED or dispatching data.
             * AirBoat never mutates URI/config while this worker is running. */
            xSemaphoreGiveRecursive(client->lock);
            int result = esp_transport_connect(client->transport,
                                               client->config->host,
                                               client->config->port,
                                               client->config->network_timeout_ms);
            xSemaphoreTakeRecursive(client->lock, portMAX_DELAY);
            if (!client->run ||
                    (xEventGroupGetBits(client->status_bits) & REQUESTED_STOP_BIT)) {
                client->run = false;
                break;
            }
'''


def patched(data):
    if hashlib.sha256(data).hexdigest() != BASE_SHA256:
        raise ValueError('WebSocket dependency changed; review connect patch before building')
    source = data.decode('utf-8')
    if source.count(BEFORE) != 1:
        raise ValueError('Expected exactly one blocking WebSocket INIT connect')
    return source.replace(BEFORE, AFTER)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    result = patched(args.source.read_bytes())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result, encoding='utf-8', newline='\n')
