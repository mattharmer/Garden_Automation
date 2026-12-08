<?php

// Accepts a numeric light reading and writes it into sensor.html.
// Non-numeric input is rejected. The value written into the HTML is escaped.

if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST' || !isset($_POST['light']) || is_array($_POST['light'])) {
    http_response_code(400);
    echo 'Invalid light value.';
    exit;
}

$raw = trim((string)$_POST['light']);
if ($raw === '' || strlen($raw) > 32 || !is_numeric($raw)) {
    http_response_code(400);
    echo 'Invalid light value.';
    exit;
}

$light = (float)$raw;
if (!is_finite($light)) {
    http_response_code(400);
    echo 'Invalid light value.';
    exit;
}

$lightText = rtrim(rtrim(number_format($light, 4, '.', ''), '0'), '.');
if ($lightText === '' || $lightText === '-') {
    $lightText = '0';
}
$lightText = htmlspecialchars($lightText, ENT_QUOTES, 'UTF-8');

$write = '<p>Light Level: ' . $lightText . ' %</p>';
if (file_put_contents('sensor.html', $write) === false) {
    http_response_code(500);
    echo 'Write failed.';
    exit;
}
