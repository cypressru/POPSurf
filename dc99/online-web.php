<?php
/* POPSurf (DC99 edition) - https helper. Upload to dc99.net as  online/web.php  (plain http, never redirect it to https).
   The Dreamcast has no TLS, so POPSurf asks this file to fetch https:// pages for it:
       GET/POST /online/web.php?u=<the https address, url-encoded>
   It passes the browser's cookies and form data along, and hands back the page, its type, its cookies and any
   redirect - without following redirects itself, so the Dreamcast keeps track of where it really is.
   Safety: only public http/https addresses (never this server's own network), only the POPSurf browser,
   2 MB per answer, 20 s per fetch. Nothing is logged or stored here. */

header('Cache-Control: no-store');
$fail = function ($code, $msg) {
    http_response_code($code); header('Content-Type: text/html; charset=utf-8');
    echo '<html><body bgcolor="#0c0e11" text="#ece8e1"><h3 style="color:#ff7b00">POPSurf</h3><p>', htmlspecialchars($msg), '</p></body></html>';
    exit;
};

$ua = $_SERVER['HTTP_USER_AGENT'] ?? '';
if (stripos($ua, 'POPSurf') === false && stripos($ua, 'DreamSurf') === false && stripos($ua, 'DC99Web') === false) $fail(403, 'This helper is only for the POPSurf browser on Dreamcast.');
if (!function_exists('curl_init')) $fail(500, 'cURL is not available on this server.');

$u = (string)($_GET['u'] ?? '');
$p = parse_url($u);
if (!$p || !in_array(strtolower($p['scheme'] ?? ''), ['https', 'http'], true) || empty($p['host']) || strlen($u) > 2000)
    $fail(400, 'That address could not be opened.');

/* never reach into dc99.net's own network: the host has to resolve to public addresses only */
$host = $p['host'];
$ips = filter_var($host, FILTER_VALIDATE_IP) ? [$host] : (@gethostbynamel($host) ?: []);
if (!$ips) $fail(502, 'Could not find ' . $host . '.');
foreach ($ips as $ip)
    if (!filter_var($ip, FILTER_VALIDATE_IP, FILTER_FLAG_NO_PRIV_RANGE | FILTER_FLAG_NO_RES_RANGE)) $fail(403, 'That address is not on the public internet.');
$port = (int)($p['port'] ?? (strtolower($p['scheme']) === 'https' ? 443 : 80));
if (!in_array($port, [80, 443, 8080, 8443], true)) $fail(403, 'That port is not allowed.');

$method = $_SERVER['REQUEST_METHOD'] === 'POST' ? 'POST' : 'GET';
$send = ['User-Agent: ' . $ua, 'Accept: ' . ($_SERVER['HTTP_ACCEPT'] ?? '*/*'), 'Accept-Language: en'];
if (!empty($_SERVER['HTTP_COOKIE'])) $send[] = 'Cookie: ' . $_SERVER['HTTP_COOKIE'];
if (!empty($_SERVER['HTTP_RANGE'])) $send[] = 'Range: ' . $_SERVER['HTTP_RANGE'];

$status = 0; $ctype = ''; $loc = ''; $cookies = [];
$ch = curl_init($u);
curl_setopt_array($ch, [
    CURLOPT_RETURNTRANSFER => true, CURLOPT_FOLLOWLOCATION => false, CURLOPT_ENCODING => '',
    CURLOPT_CONNECTTIMEOUT => 8, CURLOPT_TIMEOUT => 20, CURLOPT_HTTPHEADER => $send,
    CURLOPT_PROTOCOLS => CURLPROTO_HTTP | CURLPROTO_HTTPS,
    CURLOPT_RESOLVE => [$host . ':' . $port . ':' . $ips[0]],   /* connect to the address that was checked above */
    CURLOPT_HEADERFUNCTION => function ($ch, $line) use (&$status, &$ctype, &$loc, &$cookies) {
        if (preg_match('#^HTTP/\S+\s+(\d{3})#', $line, $m)) { $status = (int)$m[1]; $cookies = []; $loc = ''; $ctype = ''; }
        elseif (stripos($line, 'Content-Type:') === 0) $ctype = trim(substr($line, 13));
        elseif (stripos($line, 'Location:') === 0) $loc = trim(substr($line, 9));
        elseif (stripos($line, 'Set-Cookie:') === 0) $cookies[] = trim(substr($line, 11));
        return strlen($line);
    },
    CURLOPT_NOPROGRESS => false,
    CURLOPT_PROGRESSFUNCTION => function ($ch, $dlt, $dl) { return $dl > 2 * 1024 * 1024 ? 1 : 0; },   /* stop past 2 MB */
]);
if ($method === 'POST') {
    curl_setopt($ch, CURLOPT_POST, true);
    if (stripos($_SERVER['CONTENT_TYPE'] ?? '', 'multipart/form-data') !== false) {
        /* a file upload (e.g. a VMU save): PHP has already unpacked it, so send the same fields and files on */
        $fields = $_POST;
        foreach ($_FILES as $k => $f)
            if (is_array($f) && is_string($f['tmp_name'] ?? null) && $f['tmp_name'] !== '')
                $fields[$k] = new CURLFile($f['tmp_name'], $f['type'] ?: 'application/octet-stream', $f['name']);
        curl_setopt($ch, CURLOPT_POSTFIELDS, $fields);   /* (cURL writes its own multipart Content-Type) */
    } else {
        curl_setopt($ch, CURLOPT_POSTFIELDS, file_get_contents('php://input'));
        if (!empty($_SERVER['CONTENT_TYPE'])) curl_setopt($ch, CURLOPT_HTTPHEADER, array_merge($send, ['Content-Type: ' . $_SERVER['CONTENT_TYPE']]));
    }
}
$body = curl_exec($ch);
$err = curl_error($ch);
curl_close($ch);
if ($body === false || !$status) $fail(502, 'The site did not answer' . ($err ? ' (' . $err . ')' : '') . '.');

http_response_code($status);
header('Content-Type: ' . ($ctype ?: 'text/html'));
foreach ($cookies as $c) header('Set-Cookie: ' . $c, false);
if ($loc !== '') header('Location: ' . $loc);
header('X-DC99-Web: ' . $u);
echo $body;
