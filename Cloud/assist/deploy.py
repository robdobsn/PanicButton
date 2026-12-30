"""Deploy the assistant service as an AWS Lambda with a Function URL, from this folder, with boto3.

    uv run --with "boto3[crt]" python deploy.py [--region eu-west-2] [--key <device key>] [--model <bedrock model id>] [--voice Arthur]
    uv run --with "boto3[crt]" python deploy.py --delete

Needs AWS credentials where boto3 finds them (`aws login` with the AWS CLI v2, which is what needs the [crt] extra, or
`aws configure`, or AWS_ACCESS_KEY_ID / AWS_SECRET_ACCESS_KEY) for an identity allowed to make IAM roles and Lambda functions. The first run creates: an IAM role
(panicbutton-assist-role: logs, Transcribe, Polly, Bedrock invoke), the function (Python 3.12, 1024 MB, 30 s)
and its Function URL (no AWS auth: the service checks X-Device-Key itself). Later runs update the code and settings.
Without --key a new random key is made on the first deploy and kept across updates; the URL and the key are printed
at the end, to be entered on the device's Voice tab.

Bedrock: the default model is Claude Haiku 4.5 through the `eu.` inference profile (`--model eu.anthropic.claude-haiku-5-5` for
5.5, cheaper, once the account is allowed it). Anthropic models also need the account's one-off use case form:
`aws bedrock put-use-case-for-model-access` (see the README) (Anthropic models need a profile id,
not the bare model id, for on-demand calls). If a model fails, free-form questions get the tease, the button's own
commands still work, and the reason is in the log: `aws logs tail /aws/lambda/panicbutton-assist --since 30m`.
"""
import argparse
import io
import json
import os
import secrets
import shutil
import subprocess
import sys
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
NAME = os.environ.get("ASSIST_FUNCTION", "panicbutton-assist")      # the Lambda function (and its role) to make or update
ROLE = NAME + "-role"
POLICY = {
    "Version": "2012-10-17",
    "Statement": [
        {"Effect": "Allow", "Action": ["transcribe:TranscribeAudio", "transcribe:StartStreamTranscription", "transcribe:StartStreamTranscriptionWebSocket"], "Resource": "*"},
        {"Effect": "Allow", "Action": ["polly:SynthesizeSpeech"], "Resource": "*"},
        {"Effect": "Allow", "Action": ["bedrock:InvokeModel", "bedrock:InvokeModelWithResponseStream"], "Resource": "*"},
    ],
}
TRUST = {"Version": "2012-10-17", "Statement": [{"Effect": "Allow", "Principal": {"Service": "lambda.amazonaws.com"}, "Action": "sts:AssumeRole"}]}


def build_zip():
    """handler.py, grammar.py, moods.py and the dependencies as Linux x86_64 wheels for the Lambda runtime."""
    pkg = os.path.join(HERE, "build", "pkg")
    shutil.rmtree(pkg, ignore_errors=True)
    os.makedirs(pkg)
    req = os.path.join(HERE, "requirements.txt")
    uv = shutil.which("uv")
    if uv:
        # uv's installer (the Python that "uv run" makes has no pip)
        cmd = [uv, "pip", "install", "-q", "-r", req, "--target", pkg, "--python-platform", "x86_64-manylinux2014",
               "--python-version", "3.12", "--only-binary", ":all:"]
    else:
        cmd = [sys.executable, "-m", "pip", "install", "-q", "-r", req, "--target", pkg,
               "--platform", "manylinux2014_x86_64", "--only-binary=:all:", "--python-version", "3.12", "--implementation", "cp"]
    print("packaging the Lambda:", " ".join(cmd[1:3]))
    subprocess.run(cmd, check=True)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for root, _, files in os.walk(pkg):
            for f in files:
                p = os.path.join(root, f)
                z.write(p, os.path.relpath(p, pkg))
        for f in ("handler.py", "grammar.py", "moods.py"):
            z.write(os.path.join(HERE, f), f)
    data = buf.getvalue()
    print(f"package {len(data) / 1e6:.1f} MB")
    return data


def wait_updated(lam):
    for _ in range(60):
        cfg = lam.get_function_configuration(FunctionName=NAME)
        if cfg.get("LastUpdateStatus") != "InProgress" and cfg.get("State") != "Pending":
            return cfg
        time.sleep(2)
    sys.exit("the function stayed 'updating' for two minutes")


def main():
    import boto3
    from botocore.exceptions import ClientError

    ap = argparse.ArgumentParser()
    ap.add_argument("--region", default=os.environ.get("AWS_REGION", "eu-west-2"))
    ap.add_argument("--key", help="the device key(s), comma separated; a new one is made on a first deploy")
    ap.add_argument("--model", help="Bedrock model id (default in handler.py)")
    ap.add_argument("--voice", help="Polly voice (default Arthur, en-GB)")
    ap.add_argument("--persona", help="extra lines for the model's instructions")
    ap.add_argument("--wake-name", help="the name in the wake word, dropped from the start of requests (kept across updates)")
    ap.add_argument("--stt", choices=("transcribe", "stream", "deepgram", "groq"),
                    help="speech to text: transcribe (TranscribeAudio, the default), stream (Transcribe streaming), deepgram, groq")
    ap.add_argument("--deepgram-key", default=os.environ.get("DEEPGRAM_API_KEY"), help="Deepgram API key (default: DEEPGRAM_API_KEY)")
    ap.add_argument("--groq-key", default=os.environ.get("GROQ_API_KEY"), help="Groq API key (default: GROQ_API_KEY)")
    ap.add_argument("--delete", action="store_true", help="remove the function, its URL and the role")
    args = ap.parse_args()
    session = boto3.Session(region_name=args.region)
    lam = session.client("lambda")
    iam = session.client("iam")
    acct = session.client("sts").get_caller_identity()["Account"]

    if args.delete:
        for fn, kw in ((lam.delete_function_url_config, {"FunctionName": NAME}), (lam.delete_function, {"FunctionName": NAME}),
                       (iam.delete_role_policy, {"RoleName": ROLE, "PolicyName": NAME}),
                       (iam.detach_role_policy, {"RoleName": ROLE, "PolicyArn": "arn:aws:iam::aws:policy/service-role/AWSLambdaBasicExecutionRole"}),
                       (iam.delete_role, {"RoleName": ROLE})):
            try:
                fn(**kw)
                print("deleted", fn.__name__.replace("delete_", "").replace("detach_", ""))
            except ClientError as e:
                print("skip", fn.__name__, e.response["Error"]["Code"])
        return

    # The role
    try:
        role_arn = iam.get_role(RoleName=ROLE)["Role"]["Arn"]
    except ClientError:
        role_arn = iam.create_role(RoleName=ROLE, AssumeRolePolicyDocument=json.dumps(TRUST),
                                   Description="Panic Button assistant service")["Role"]["Arn"]
        iam.attach_role_policy(RoleName=ROLE, PolicyArn="arn:aws:iam::aws:policy/service-role/AWSLambdaBasicExecutionRole")
        print("created role", ROLE, "- waiting for it to propagate")
        time.sleep(12)
    iam.put_role_policy(RoleName=ROLE, PolicyName=NAME, PolicyDocument=json.dumps(POLICY))

    # Environment: keep what is there, apply what was given
    env = {}
    exists = True
    try:
        env = lam.get_function_configuration(FunctionName=NAME).get("Environment", {}).get("Variables", {})
    except ClientError:
        exists = False
    if args.key:
        env["ASSIST_KEYS"] = args.key
    elif not env.get("ASSIST_KEYS"):
        env["ASSIST_KEYS"] = secrets.token_urlsafe(24)
        print("made a new device key")
    if args.model:
        env["ASSIST_MODEL"] = args.model
    if args.voice:
        env["ASSIST_VOICE"] = args.voice
    if args.persona is not None:
        env["ASSIST_PERSONA"] = args.persona
    if args.wake_name is not None:
        env["ASSIST_WAKE_NAME"] = args.wake_name
    if args.stt:
        env["ASSIST_STT"] = args.stt
    if args.deepgram_key:
        env["DEEPGRAM_API_KEY"] = args.deepgram_key
    if args.groq_key:
        env["GROQ_API_KEY"] = args.groq_key
    stt = env.get("ASSIST_STT", "transcribe")
    if stt in ("deepgram", "groq") and not env.get({"deepgram": "DEEPGRAM_API_KEY", "groq": "GROQ_API_KEY"}[stt]):
        print(f"warning: --stt {stt} without its API key: every request will fall back to Transcribe streaming")

    code = build_zip()
    if exists:
        lam.update_function_code(FunctionName=NAME, ZipFile=code)
        wait_updated(lam)
        lam.update_function_configuration(FunctionName=NAME, Environment={"Variables": env}, Timeout=30, MemorySize=1024,
                                          Runtime="python3.12", Handler="handler.lambda_handler")
        wait_updated(lam)
        print("updated", NAME)
    else:
        for attempt in range(6):
            try:
                lam.create_function(FunctionName=NAME, Runtime="python3.12", Role=role_arn, Handler="handler.lambda_handler",
                                    Code={"ZipFile": code}, Timeout=30, MemorySize=1024, Architectures=["x86_64"],
                                    Environment={"Variables": env}, Description="Panic Button: speech, replies, the mode grammar")
                break
            except ClientError as e:
                if "role" in str(e).lower() and attempt < 5:
                    time.sleep(6)       # the new role isn't usable by Lambda for a few seconds
                    continue
                raise
        wait_updated(lam)
        print("created", NAME)

    # The URL, open to the world (the service checks the device key itself). A public URL needs the resource policy
    # to grant both InvokeFunctionUrl and InvokeFunction to everyone, each limited to AuthType NONE; made every run
    # (an existing statement is left alone)
    try:
        url = lam.get_function_url_config(FunctionName=NAME)["FunctionUrl"]
    except ClientError:
        url = lam.create_function_url_config(FunctionName=NAME, AuthType="NONE")["FunctionUrl"]
    # InvokeFunctionUrl is limited to AuthType NONE; InvokeFunction to calls that come in through the URL (so nobody
    # can invoke the function directly from another account)
    for sid, action, cond in (("url-public", "lambda:InvokeFunctionUrl", {"FunctionUrlAuthType": "NONE"}),
                              ("url-public-invoke", "lambda:InvokeFunction", {"InvokedViaFunctionUrl": True})):
        try:
            lam.add_permission(FunctionName=NAME, StatementId=sid, Action=action, Principal="*", **cond)
            print("granted", action, "on the URL")
        except ClientError as e:
            if e.response["Error"]["Code"] != "ResourceConflictException":
                raise
    url = url.rstrip("/")
    print()
    print(f"account {acct}, region {args.region}")
    print(f"URL         {url}")
    print(f"device key  {env['ASSIST_KEYS']}")
    print(f"model       {env.get('ASSIST_MODEL', '(handler default)')}   voice {env.get('ASSIST_VOICE', 'Arthur')}   speech to text {stt}")
    print()
    print("Enter the URL and key on the device's Voice tab (Assistant service), then Check connection. Try it from here with:")
    print(f"  python test_assist.py {url} --key {env['ASSIST_KEYS']} --wav party16.wav")


if __name__ == "__main__":
    main()
