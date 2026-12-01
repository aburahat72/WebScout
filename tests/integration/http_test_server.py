import sys
import time
import threading
import subprocess
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        if self.path == "/ok":
            body = b"WebScout integration response"
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("X-Final-Response", "yes")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/redirect":
            body = b"redirect response"
            self.send_response(302)
            self.send_header("Location", "/ok")
            self.send_header("X-Redirect-Only", "yes")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/large":
            body = b"A" * 128
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/large-header":
            body = b"header test"
            self.send_response(200)
            self.send_header("X-Large", "A" * 2048)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/html":
            body = b"<html><body><h1>WebScout</h1></body></html>"
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/redirect-to-html":
            body = b"redirecting"
            self.send_response(302)
            self.send_header("Location", "/html")
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/robots.txt":
            body = (
                b"User-agent: *\n"
                b"Disallow: /private/\n"
                b"Allow: /private/open\n"
            )
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/site":
            body = (
                b"<html><head><title>Site Home</title></head><body>"
                b"<h1>WebScout Site</h1>"
                b"<a href='/site/about'>About</a>"
                b"<a href='/private/secret'>Secret</a>"
                b"</body></html>"
            )
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/site/about":
            body = (
                b"<html><head><title>Site About</title></head><body>"
                b"<p>About WebScout crawler</p>"
                b"<a href='/site'>Home</a>"
                b"</body></html>"
            )
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/pdf":
            body = b"%PDF-1.7 dummy binary payload"
            self.send_response(200)
            self.send_header("Content-Type", "application/pdf")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        elif self.path == "/slow":
            time.sleep(0.5)
            body = b"slow response"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

        else:
            self.send_error(404)

    def log_message(self, format, *args):
        pass


class QuietThreadingHTTPServer(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        _, exc, _ = sys.exc_info()
        if isinstance(exc, (BrokenPipeError, ConnectionResetError)):
            return
        super().handle_error(request, client_address)


def main():
    executable = sys.argv[1]

    server = QuietThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True

    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()

    try:
        import os
        env = os.environ.copy()
        env["WEBSCOUT_TEST_BASE_URL"] = (
            f"http://127.0.0.1:{server.server_port}"
        )

        result = subprocess.run([executable], env=env, check=False)
        return result.returncode
    finally:
        server.shutdown()
        server.server_close()


if __name__ == "__main__":
    sys.exit(main())
